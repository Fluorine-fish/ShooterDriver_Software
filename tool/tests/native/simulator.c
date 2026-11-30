/* 本机故障注入：编译实际 Flash 和 IAP 代码，替换硬件端口。 */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "BspFlash.h"
#include "BootLoader.h"
#include "BspUsbVcp.h"

static uint8_t flash_log[128U * 1024U];
static uint8_t flash_app[BOOT_APP_SIZE];
static uint8_t flash_boot_info[128U * 1024U];
#undef BSP_FLASH_LOG_ADDR
#define BSP_FLASH_LOG_ADDR ((uintptr_t)flash_log)

static uint32_t tick, generation, irq_context;
static int words_until_failure = -1;
static bool connected, erase_fail, program_fail;
static unsigned erase_count, jump_count;
static uint8_t rx[4096], tx[4096];
static size_t rx_head, rx_tail, tx_length;

uint32_t __get_IPSR(void) { return irq_context; }
uint32_t __get_PRIMASK(void) { return 0; }
uint32_t __get_BASEPRI(void) { return 0; }
void FLASH_FlushCaches(void) {}
uint32_t HAL_GetTick(void) { return tick; }
HAL_StatusTypeDef HAL_FLASH_Unlock(void) { return HAL_OK; }
HAL_StatusTypeDef HAL_FLASH_Lock(void) { return HAL_OK; }
static void *SimFlashPointer(uintptr_t address, size_t length) {
    if (address >= BOOT_APP_ADDR && address < BOOT_APP_END) {
        assert(length <= BOOT_APP_END - address);
        return flash_app + (address - BOOT_APP_ADDR);
    }
    if (address >= BOOT_INFO_ADDR && address < BOOT_INFO_ADDR + sizeof(flash_boot_info)) {
        assert(length <= BOOT_INFO_ADDR + sizeof(flash_boot_info) - address);
        return flash_boot_info + (address - BOOT_INFO_ADDR);
    }
    return (void *)address;
}

HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uintptr_t address, uint64_t value) {
    (void)type;
    if (address >= BOOT_APP_ADDR && address < BOOT_APP_END && program_fail) return HAL_ERROR;
    assert((address >= BOOT_APP_ADDR && address < BOOT_INFO_ADDR + sizeof(flash_boot_info)) ||
           (address >= (uintptr_t)flash_log && address + 4 <= (uintptr_t)flash_log + sizeof(flash_log)));
    void *target = SimFlashPointer(address, 4);
    if (words_until_failure == 0) return HAL_ERROR;
    if (words_until_failure > 0) --words_until_failure;
    uint32_t old, word = (uint32_t)value;
    memcpy(&old, target, 4);
    assert((old & word) == word);
    memcpy(target, &word, 4);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *erase, uint32_t *sector_error) {
    if (erase->Sector == FLASH_SECTOR_10) {
        assert(erase->NbSectors == 1U);
        memset(flash_boot_info, 0xFF, sizeof(flash_boot_info));
    } else {
        assert(erase->Sector == FLASH_SECTOR_2 && erase->NbSectors == 8U);
        ++erase_count;
        if (erase_fail) {
            *sector_error = FLASH_SECTOR_2;
            return HAL_ERROR;
        }
        memset(flash_app, 0xFF, sizeof(flash_app));
    }
    *sector_error = UINT32_MAX;
    return HAL_OK;
}

#include "../../../UserFile/Bsp/BspFlash.c"

/* 将 BootFlash 的 Flash 读操作映射到模拟内存，保留生产地址和边界检查。 */
#undef memcpy
#define memcpy(dst, src, len) memcpy(dst, SimFlashPointer((uintptr_t)(src), len), len)
#define memcmp(ptr, data, len) memcmp(SimFlashPointer((uintptr_t)(ptr), len), data, len)
#define BspFlash_Crc32(ptr, len) BspFlash_Crc32(SimFlashPointer((uintptr_t)(ptr), len), len)
#include "../../../BootLoader/UserFile/BootFlash.c"
#undef BspFlash_Crc32
#undef memcmp
#undef memcpy

bool BspUsbVcp_IsReady(void) { return connected; }
size_t BspUsbVcp_GetTxFree(void) { return connected ? VCP_TX_CAPACITY - tx_length : 0; }
void BspUsbVcp_GetStats(BspUsbVcpStatus_s *out) {
    memset(out, 0, sizeof(*out));
    out->session_count = generation;
}
size_t BspUsbVcp_Read(uint8_t *out, size_t capacity) {
    size_t count = rx_head - rx_tail;
    if (count > capacity) count = capacity;
    memcpy(out, rx + rx_tail, count);
    rx_tail += count;
    return count;
}
size_t BspUsbVcp_Write(const uint8_t *data, size_t length) {
    assert(tx_length + length <= sizeof(tx));
    memcpy(tx + tx_length, data, length);
    tx_length += length;
    return length;
}
bool BootLoader_VectorValid(uint32_t size) {
    uint32_t stack, reset;
    memcpy(&stack, flash_app, 4);
    memcpy(&reset, flash_app + 4, 4);
    return size >= 8 && size <= sizeof(flash_app) && stack > 0x20000000 &&
           stack <= 0x2001FFF8 && stack % 8 == 0 && (reset & 1) &&
           (reset & ~1U) >= 0x08008008 && (reset & ~1U) < 0x08008000 + size;
}
void BootLoader_Jump(void) { if (BootLoader_IsBootable()) ++jump_count; }

#include "../../../BootLoader/UserFile/IapUsb.c"

void SimReset(int erase) {
    if (erase) {
        memset(flash_log, 0xFF, sizeof(flash_log));
        memset(flash_app, 0xFF, sizeof(flash_app));
        memset(flash_boot_info, 0xFF, sizeof(flash_boot_info));
    }
    tick = 0; generation = 1; irq_context = 0;
    rx_head = rx_tail = tx_length = 0;
    words_until_failure = -1;
    connected = true; erase_fail = program_fail = false;
    erase_count = jump_count = 0;
    IapUsb_Init(true);
    IapUsb_Poll();
}
void SimReceive(const uint8_t *data, uint32_t length) {
    assert(rx_tail == rx_head && length <= sizeof(rx));
    memcpy(rx, data, length);
    rx_tail = 0; rx_head = length;
    for (uint32_t i = 0; i <= length; ++i) IapUsb_Poll();
}
uint32_t SimRead(uint8_t *out) {
    uint32_t count = tx_length;
    memcpy(out, tx, count);
    tx_length = 0;
    IapUsb_Poll();
    return count;
}
void SimAdvance(uint32_t ms) { tick += ms; IapUsb_Poll(); }
void SimReconnect(void) {
    connected = false; IapUsb_Poll();
    connected = true; ++generation; rx_head = rx_tail = tx_length = 0;
    IapUsb_Poll();
}
void SimWaitBoot(void) { IapUsb_Init(!BootLoader_IsBootable()); IapUsb_Poll(); }
void SimPowerCut(int words) { words_until_failure = words; }
void SimIrq(int value) { irq_context = value; }
void SimFlashError(int value) { erase_fail = program_fail = value; }
uint32_t SimErases(void) { return erase_count; }
uint32_t SimJumps(void) { return jump_count; }
void SimCorrupt(uint32_t offset) { assert(offset < sizeof(flash_log)); flash_log[offset] ^= 1; }
void SimExport(uint8_t *out) { memcpy(out, flash_log, sizeof(flash_log)); }
void SimImport(const uint8_t *in) { memcpy(flash_log, in, sizeof(flash_log)); }
