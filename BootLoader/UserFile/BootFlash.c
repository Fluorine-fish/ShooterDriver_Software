/**
*   @file BootFlash.c
*   @brief STM32F405 APP 与 Sector 10 BootInfo 的擦写
*   @date 2026/11/25
*/
#include "BootLoader.h"
#include "BspFlash.h"
#include "stm32f4xx_hal.h"
#include <string.h>

_Static_assert(BOOT_INFO_ADDR == ADDR_FLASH_SECTOR_10, "BootInfo sector address");

static void BootFlash_ClearFlags(void) {
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                           FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);
}

static bool BootFlash_EraseSectors(uint32_t sector, uint32_t count) {
    FLASH_EraseInitTypeDef erase = {0};
    erase.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase.Banks = FLASH_BANK_1;
    erase.Sector = sector;
    erase.NbSectors = count;
    erase.VoltageRange = FLASH_VOLTAGE_RANGE_3;
    uint32_t sector_error = UINT32_MAX;
    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    BootFlash_ClearFlags();
    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&erase, &sector_error);
    HAL_FLASH_Lock();
    return result == HAL_OK && sector_error == UINT32_MAX;
}

static bool BootFlash_Program(uintptr_t address, const uint8_t *data, uint32_t length) {
    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    BootFlash_ClearFlags();
    HAL_StatusTypeDef result = HAL_OK;
    for (uint32_t i = 0; i < length; i += 4U) {
        uint32_t word;
        memcpy(&word, data + i, sizeof(word));
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address + i, word);
        if (result != HAL_OK) break;
    }
    FLASH_FlushCaches();
    HAL_FLASH_Lock();
    return result == HAL_OK && memcmp((const void *)address, data, length) == 0;
}

bool BootLoader_EraseApp(void) {
    return BootFlash_EraseSectors(FLASH_SECTOR_2, FLASH_SECTOR_9 - FLASH_SECTOR_2 + 1U);
}

bool BootLoader_WriteApp(uint32_t offset, const uint8_t *data, uint32_t length) {
    if (data == NULL || length == 0U || (offset & 3U) != 0U || (length & 3U) != 0U ||
        offset > BOOT_APP_SIZE || length > BOOT_APP_SIZE - offset) return false;
    return BootFlash_Program(BOOT_APP_ADDR + offset, data, length);
}

/* Sector 10 每次升级擦一次，两个固定位置分别存放 UPDATING 和 VALID。 */
static bool BootFlash_ReadInfo(uintptr_t address, uint32_t state, BootInfo_s *info) {
    memcpy(info, (const void *)address, sizeof(*info));
    return info->magic == BOOT_INFO_MAGIC && info->state == state &&
           info->app_addr == BOOT_APP_ADDR && info->app_size >= 8U &&
           info->app_size <= BOOT_APP_SIZE;
}

void BootLoader_ReadInfo(BootInfo_s *info) {
    if (BootFlash_ReadInfo(BOOT_INFO_ADDR + sizeof(*info), BOOT_STATE_VALID, info) ||
        BootFlash_ReadInfo(BOOT_INFO_ADDR, BOOT_STATE_UPDATING, info)) return;
    memset(info, 0xFF, sizeof(*info));
}

bool BootLoader_IsBootable(void) {
    BootInfo_s info;
    return BootFlash_ReadInfo(BOOT_INFO_ADDR + sizeof(info), BOOT_STATE_VALID, &info) &&
           BootLoader_VectorValid(info.app_size);
}

bool BootLoader_WriteInfo(const BootInfo_s *info) {
    uintptr_t address = BOOT_INFO_ADDR;
    if (info->state == BOOT_STATE_UPDATING) {
        if (!BootFlash_EraseSectors(FLASH_SECTOR_10, 1U)) return false;
    } else if (info->state == BOOT_STATE_VALID) {
        address += sizeof(*info);
    } else {
        return false;
    }
    const uint8_t *bytes = (const uint8_t *)info;
    /* 其余字段写完并回读后，最后写入 magic 提交记录。 */
    return BootFlash_Program(address + sizeof(info->magic), bytes + sizeof(info->magic),
                             sizeof(*info) - sizeof(info->magic)) &&
           BootFlash_Program(address, bytes, sizeof(info->magic));
}

uint32_t BootLoader_AppCrc(uint32_t length) {
    return BspFlash_Crc32((const void *)(uintptr_t)BOOT_APP_ADDR, length);
}

bool BootLoader_MatchesApp(uint32_t offset, const uint8_t *data, uint32_t length) {
    return offset <= BOOT_APP_SIZE && length <= BOOT_APP_SIZE - offset &&
           memcmp((const void *)(uintptr_t)(BOOT_APP_ADDR + offset), data, length) == 0;
}
