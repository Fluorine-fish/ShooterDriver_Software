/**
*   @file FocComm.c
*   @brief 
*   @author Wenxin HU
*   @date 2026/11/18
*   @version 1.0
*   @note
*/
#include "FocComm.h"
#include "BspCan.h"
#include "BspDwt.h"
#include "FocAlg.h"
#include "FocApp.h"

extern BspCan_s Can1;
extern Foc_s Foc;
extern volatile FocApp_MotorParam_State_s motorparma_status;
extern volatile Foc_MotorData_s shadow_motor_data;

void FocComm_DecodeCmd(Foc_s* foc, uint8_t *cmd) {
    if (Can1.is_time_out) {
        foc->cmd_target.current = 0;
        foc->cmd_target.rpm = 0;
    }else {
        uint8_t id = Can1.tx_id & 0xFF;
        int16_t tmp_current = (int16_t)((cmd[0] << 8) | (cmd[1]));

        switch (id) {
            case 0x01: case 0x05: default:
                break;
            case 0x02: case 0x06:
                tmp_current = (int16_t)((cmd[2] << 8) | (cmd[3]));
                break;
            case 0x03: case 0x07:
                tmp_current = (int16_t)((cmd[4] << 8) | (cmd[5]));
                break;
            case 0x04: case 0x08:
                tmp_current = (int16_t)((cmd[6] << 8) | (cmd[7]));
                break;
        }

        if (tmp_current > 10000) tmp_current = 10000;
        else if (tmp_current < -10000) tmp_current = -10000;

        foc->cmd_target.current = ((float)tmp_current / 1000.f);
        foc->cmd_target.rpm = 0;
    }
}

void FocComm_Transmit(const Foc_s* foc, float feedback_rpm, bool report_speed) {
    uint8_t buf[8] = {0};

    float theta_normalized = foc->fdb_theta_m / DOUBLE_PI;
    theta_normalized -= (float)(int)theta_normalized;
    if (theta_normalized < 0.f) theta_normalized += 1.f;

    uint16_t theta_raw = (uint16_t)(theta_normalized * 8192.f);
    if (theta_raw > 8191U) theta_raw = 8191U;

    // 启动鸣叫期间只屏蔽通信转速，保留控制和调试使用的实际反馈。
    int16_t rpm_raw = report_speed ?
        (int16_t)FocMath_Clamp(feedback_rpm, -32768.f, 32767.f) : 0;

    float current_a = FocMath_Clamp(foc->fdb_i_dq[1], -10.f, 10.f);
    int16_t torque_current_raw = (int16_t)(current_a * 1000.f);

    buf[0] = (uint8_t)((uint16_t)theta_raw >> 8);
    buf[1] = (uint8_t)theta_raw;

    buf[2] = (uint8_t)((uint16_t)rpm_raw >> 8);
    buf[3] = (uint8_t)rpm_raw;

    buf[4] = (uint8_t)((uint16_t)torque_current_raw >> 8);
    buf[5] = (uint8_t)torque_current_raw;

    BspCan_Transmit(&Can1, buf);
}

void FocComm_SetCanId(int id) {
    if (id < 1 || id > 8) return;
    else if (id < 5) {
        Can1.rx_id = 0x200;
        Can1.tx_id = 0x200 + id;
    }else {
        Can1.rx_id = 0x1FF;
        Can1.tx_id = 0x200 + id;
    }
}

void FocComm_GetCanId(uint32_t *tx_id, uint32_t *rx_id) {
    *tx_id = Can1.tx_id;
    *rx_id = Can1.rx_id;
}

int FocComm_GetCanStatus() {
    if (Can1.is_time_out) return -1;
    else return 0;
}

int FocComm_GetMotorType() {
    return (int)Foc.motor_data.motor_type;
}

int FocComm_SetMotorType(int motor_type) {
    if (!(motor_type == 1 || motor_type ==2)) return -1;

    switch (motor_type) {
        default: case 1:
            shadow_motor_data.motor_type = MOTOR_M2006;
            shadow_motor_data.rs = M2006_MOTOR_RS;
            shadow_motor_data.ls = M2006_MOTOR_LS;
            shadow_motor_data.pole_pairs = M2006_MOTOR_POLE_PAIRS;
            shadow_motor_data.current_controller_cross_freq = M2006_CURRENT_CONTROLLER_CROSS_FREQ;
            shadow_motor_data.iq_target_ramp_acc_rate = M2006_IQ_TARGET_RAMP_ACC_RATE;
            shadow_motor_data.iq_target_ramp_dec_rate = M2006_IQ_TARGET_RAMP_DEC_RATE;

            // 重新对齐，参数辨识，编码器校准
            Foc.encoder.is_calibrated = false;

            motorparma_status =  MOTOR_PARAM_UPDATED;

            break;
        case 2:
            shadow_motor_data.motor_type = MOTOR_M3508;
            shadow_motor_data.rs = M3508_MOTOR_RS;
            shadow_motor_data.ls = M3508_MOTOR_LS;
            shadow_motor_data.pole_pairs = M2006_MOTOR_POLE_PAIRS;
            shadow_motor_data.current_controller_cross_freq = M3508_CURRENT_CONTROLLER_CROSS_FREQ;
            shadow_motor_data.iq_target_ramp_acc_rate = M3508_IQ_TARGET_RAMP_ACC_RATE;
            shadow_motor_data.iq_target_ramp_dec_rate = M3508_IQ_TARGET_RAMP_DEC_RATE;

            // 重新对齐，参数辨识，编码器校准
            Foc.encoder.is_calibrated = false;

            motorparma_status =  MOTOR_PARAM_UPDATED;

            break;
    }

    return 0;
}
