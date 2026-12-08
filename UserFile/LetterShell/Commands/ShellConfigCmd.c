/**
*   @file ShellConfigCmd.c
*   @brief 
*   @author Wenxin HU
*   @date 2026/11/25
*   @version 1.0
*   @note
*/
#include "stdio.h"
#include "string.h"
#include "shell.h"
#include "ShellReply.h"
#include "FocComm.h"
#include "FocApp.h"

/** @brief 修改电调ID */
static int ShellConfig_SetCanId(int id) {
    if (id < 1 || id > 8) {
        ShellReply_Line("ERR usage: ID out of range!");
        return -1;
    }

    FocComm_SetCanId(id);

    char msg[32];
    snprintf(msg, sizeof(msg), "Set Driver CANId : %d", id);
    ShellReply_Line(msg);
    return 0;
}

/** @brief 获取电调CANID */
static int ShellSystem_GetCanId(int argc, char *argv[]) {
    (void)argv;
    if (argc != 1) {
        ShellReply_Line("ERR usage: config_get_canid");
        return -1;
    }

    uint32_t txid,rxid;
    FocComm_GetCanId(&txid, &rxid);

    char msg[64];
    snprintf(msg, sizeof(msg), "Driver TxId :  0x%x , RxId : 0x%x",
             (unsigned int)txid, (unsigned int)rxid);
    ShellReply_Line(msg);
    return 0;
}

/** @brief 获取电调CAN通讯状态 */
static int ShellSystem_GetCanStatus(int argc, char *argv[]) {
    (void)argv;
    if (argc != 1) {
        ShellReply_Line("ERR usage: config_get_can_status");
        return -1;
    }

    int status = FocComm_GetCanStatus();

    if (status == -1) ShellReply_Line("CAN TIMEOUT!");
    else if (status == 0) ShellReply_Line("CAN OK!");

    return 0;
}

/** @brief 尝试写入参数 */
static int ShellSystem_ParamsSave(int argc, char *argv[]) {
    (void)argv;
    if (argc != 1) {
        ShellReply_Line("ERR usage: config_save_params");
        return -1;
    }

    const FocApp_ConfigResult_e result = FocApp_FlashWriteSet(MOTOR_UNKNOW);
    if (result == APP_CONFIG_ACCEPTED) {
        ShellReply_Line("Save request accepted");
        return 0;
    }
    ShellReply_Line(result == APP_CONFIG_BUSY ? "ERR Flash busy" : "ERR Save requires calibrated standby");
    return -1;
}

/** @brief 获取电调当前配置的电机类型 */
static int ShellSystem_GetMotorType(int argc, char *argv[]) {
    (void)argv;
    if (argc != 1) {
        ShellReply_Line("ERR usage: config_get_motortype");
        return -1;
    }

    int type = FocComm_GetMotorType();

    if (type == 1) ShellReply_Line("Motor Type: M2006");
    else if (type == 2) ShellReply_Line("Motor Type: M3508");
    else ShellReply_Line("Motor Type: unconfigured");

    return 0;
}

static int ShellConfig_SetMotorType(int argc, char *argv[]) {
    if (argc != 2 || (strcmp(argv[1], "1") != 0 && strcmp(argv[1], "2") != 0)) {
        ShellReply_Line("ERR usage: config_set_motortype <1|2>");
        return -1;
    }

    const Foc_MotorType_e type = argv[1][0] == '1' ? MOTOR_M2006 : MOTOR_M3508;
    const FocApp_ConfigResult_e result = FocApp_FlashWriteSet(type);
    if (result == APP_CONFIG_ACCEPTED) {
        ShellReply_Line(type == MOTOR_M2006 ? "M2006 request accepted" : "M3508 request accepted");
        return 0;
    }
    ShellReply_Line(result == APP_CONFIG_BUSY ? "ERR Flash busy" : "ERR Clear fault before selecting motor");
    return -1;
}

static int ShellConfig_GetFlashStatus(int argc, char *argv[]) {
    (void)argv;
    if (argc != 1) {
        ShellReply_Line("ERR usage: config_get_flash_status");
        return -1;
    }

    BspFlashResult_e result;
    bool save_ready;
    const FocApp_FlashState_e state = FocApp_FlashGetStatus(&result, &save_ready);
    if (state == APP_FLASH_FAILED) {
        switch (result) {
            case BSP_FLASH_FULL: ShellReply_Line("ERR Flash log full"); break;
            case BSP_FLASH_CORRUPT: ShellReply_Line("ERR Flash record verification failed"); break;
            case BSP_FLASH_NOT_FOUND: ShellReply_Line("ERR Flash record missing after write"); break;
            case BSP_FLASH_BAD_ARGUMENT: ShellReply_Line("ERR Invalid Flash parameters"); break;
            case BSP_FLASH_BAD_CONTEXT: ShellReply_Line("ERR Flash request unavailable in current state"); break;
            default: ShellReply_Line("ERR Flash I/O failed"); break;
        }
    }else if (state == APP_FLASH_SAVED) {
        ShellReply_Line("Flash: saved and verified");
    }else if (state != APP_FLASH_IDLE) {
        ShellReply_Line("Flash: busy");
    }else {
        ShellReply_Line("Flash: idle");
    }
    ShellReply_Line(save_ready ? "Calibration: ready to save" : "Calibration: save unavailable");
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_set_canid, ShellConfig_SetCanId, set driver id);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_get_canid, ShellSystem_GetCanId, get driver id);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_get_can_status, ShellSystem_GetCanStatus, get CAN status);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_save_params, ShellSystem_ParamsSave, save params);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_get_motortype, ShellSystem_GetMotorType, get motor type);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_set_motortype, ShellConfig_SetMotorType, set motor type);

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) |
                 SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 config_get_flash_status, ShellConfig_GetFlashStatus, get flash status);
