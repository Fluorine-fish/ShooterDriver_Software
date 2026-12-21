/**
*   @file FocApp.c
*   @brief 
*   @author Wenxin HU
*   @date 2026/10/19
*   @version 1.0
*   @note
*/
#include "FocApp.h"
#include "FocAlg.h"
#include "FocComm.h"
#include "BspDwt.h"
#include "BspAdc.h"
#include "BspTimer.h"
#include "BspLed.h"
#include "BspCan.h"
#include "BspFlash.h"
#include "ShellPort.h"
#include <stddef.h>
#include "string.h"
#include "math.h"

extern BspAdc_s Adc;
extern BspCan_s Can1;
Foc_s Foc = {.error_code = 0};

#if PWM_HW_TEST || PWM_HW_DEFAULT_MOTOR_DATA
/* Hardware diagnostics use this preset when stored motor parameters are unavailable. */
static const Foc_MotorData_s pwm_test_motor_data = {
    .motor_type = MOTOR_M3508,
    .rs = M3508_MOTOR_RS,
    .ls = M3508_MOTOR_LS,
    .pole_pairs = M3508_MOTOR_POLE_PAIRS,
    .current_controller_cross_freq = M3508_CURRENT_CONTROLLER_CROSS_FREQ,
    .iq_target_ramp_acc_rate = M3508_IQ_TARGET_RAMP_ACC_RATE,
    .iq_target_ramp_dec_rate = M3508_IQ_TARGET_RAMP_DEC_RATE,
};
#endif

float debug_target_voltage = 0.6f;
float debug_target_omega_e = 200.f;
float debug_target_id = 0.0f;
float debug_target_iq = 0.4f;
float debug_current_controller_crossfreq = 900.f;
float debug_closeloop_target_rpm = 1000.f;

static FocApp_FlashRequest_s flash_request;
static volatile FocApp_RunStateMachine_s foc_run_state = {
    .state = APP_RUN_SELFTEST,
    .event = APP_RUN_EVENT_SELFTEST,
};
static volatile FocApp_StateMachine_s foc_state = {
    .state = APP_STATE_RESET,
    .event = APP_EVENT_RESET,
};

static bool FocApp_MotorDataValid(const Foc_MotorData_s *data) {
    return (data->motor_type == MOTOR_M2006 || data->motor_type == MOTOR_M3508) &&
           isfinite(data->rs) && data->rs > 0.f &&
           isfinite(data->ls) && data->ls > 0.f &&
           isfinite(data->pole_pairs) && data->pole_pairs > 0.f &&
           isfinite(data->current_controller_cross_freq) && data->current_controller_cross_freq > 0.f &&
           isfinite(data->iq_target_ramp_acc_rate) && data->iq_target_ramp_acc_rate > 0.f &&
           isfinite(data->iq_target_ramp_dec_rate) && data->iq_target_ramp_dec_rate > 0.f;
}

void FocApp_BspInit(void) {
    Foc_FlashParams_s stored = {0};
    uint32_t length;
    uint32_t tx_id = 0x201U;
    uint32_t rx_id = 0x200U;
    BspFlashResult_e result = BspFlash_ReadRecord(BSP_FLASH_KEY_MOTOR_PARAMS, &stored, sizeof(stored), &length);

    // v2 没有电机参数，v3 没有校准有效标志。三个版本的头部和 CAN ID 布局相同。
    const uint32_t v2_size = offsetof(Foc_FlashParams_s, motor_data) + sizeof(stored.encoder_params) + sizeof(stored.crc32);
    const uint32_t v3_size = offsetof(Foc_FlashParams_s, encoder_calib_valid) + sizeof(stored.crc32);
    const bool matching_size = (stored.version == 2U && length == v2_size) ||
                               (stored.version == 3U && length == v3_size) ||
                               (stored.version == FLASH_VERSION && length == sizeof(stored));
    if (result == BSP_FLASH_OK && matching_size && stored.magic == FLASH_MAGIC && stored.size == length) {
        uint32_t stored_crc;
        const size_t crc_offset = length - sizeof(stored_crc);
        memcpy(&stored_crc, (const uint8_t *)&stored + crc_offset, sizeof(stored_crc));
        if (stored_crc == FocAlg_Crc32_Calc(&stored, crc_offset)) {
            if (stored.tx_id <= 0x7FFU && stored.rx_id <= 0x7FFU) {
                tx_id = stored.tx_id;
                rx_id = stored.rx_id;
            }
            if (stored.version != 2U && FocApp_MotorDataValid(&stored.motor_data)) {
                if (stored.version == 3U) {
                    stored.version = FLASH_VERSION;
                    stored.size = sizeof(stored);
                    stored.encoder_params = (FocAlg_HallEncoder_Flash_s){0};
                    stored.encoder_calib_valid = 0U;
                    stored.crc32 = FocAlg_Crc32_Calc(&stored, offsetof(Foc_FlashParams_s, crc32));
                }
                Foc.flash_params = stored;
            }
        }
    }

#if PWM_HW_TEST || PWM_HW_DEFAULT_MOTOR_DATA
    if (!FocApp_MotorDataValid(&Foc.flash_params.motor_data)) {
        Foc.flash_params.motor_data = pwm_test_motor_data;
    }
#endif

    BspDwt_Init();
    BspAdc_Init();
    BspCan_Init(&Can1, &hcan1, tx_id, rx_id, CAN_TIMEOUT_MS);
    BspTimer_DisablePWM();
    BspTimer_Init();
}

void FocApp_Poll(void) {
    if (flash_request.state != APP_FLASH_WRITING) return;
    __DMB();

    Foc_FlashParams_s *params = &flash_request.params;
    BspFlashResult_e result = BSP_FLASH_BAD_ARGUMENT;
    if (FocApp_MotorDataValid(&params->motor_data)) {
        result = BspFlash_WriteRecord(BSP_FLASH_KEY_MOTOR_PARAMS, params, sizeof(*params));
    }
    if (result == BSP_FLASH_OK) {
        Foc_FlashParams_s readback;
        uint32_t length;
        result = BspFlash_ReadRecord(BSP_FLASH_KEY_MOTOR_PARAMS, &readback, sizeof(readback), &length);
        if (result == BSP_FLASH_OK) {
            if (length == sizeof(readback) && memcmp(&readback, params, sizeof(readback)) == 0) {
                *params = readback;
            }else {
                result = BSP_FLASH_CORRUPT;
            }
        }
    }
    flash_request.result = result;
    __DMB();
    flash_request.state = APP_FLASH_COMPLETE;
}

FocApp_ConfigResult_e FocApp_FlashWriteSet(Foc_MotorType_e motor_type) {
    const FocApp_FlashState_e state = flash_request.state;
    if (state == APP_FLASH_PENDING || state == APP_FLASH_WRITING || state == APP_FLASH_COMPLETE) {
        return APP_CONFIG_BUSY;
    }
    if (foc_state.state == APP_STATE_FAULT || foc_state.event == APP_EVENT_FAULT) {
        return APP_CONFIG_INVALID_STATE;
    }
    if (motor_type == MOTOR_UNKNOW) {
        if (foc_state.state != APP_STATE_RUN || foc_run_state.state != APP_RUN_STBY || !Foc.encoder.is_calibrated) {
            return APP_CONFIG_INVALID_STATE;
        }
    }else if (motor_type != MOTOR_M2006 && motor_type != MOTOR_M3508) {
        return APP_CONFIG_INVALID_STATE;
    }

    flash_request.motor_type = motor_type;
    __DMB();
    flash_request.state = APP_FLASH_PENDING;
    return APP_CONFIG_ACCEPTED;
}

FocApp_FlashState_e FocApp_FlashGetStatus(BspFlashResult_e *result, bool *save_ready) {
    const FocApp_FlashState_e state = flash_request.state;
    __DMB();
    *result = state == APP_FLASH_FAILED ? flash_request.result : BSP_FLASH_OK;
    *save_ready = foc_state.state == APP_STATE_RUN && foc_state.event != APP_EVENT_FAULT &&
                  foc_run_state.state == APP_RUN_STBY && Foc.encoder.is_calibrated &&
                  (state == APP_FLASH_IDLE || state == APP_FLASH_SAVED || state == APP_FLASH_FAILED);
    return state;
}

static void FocApp_FlashPrepareWrite(void) {
    static const Foc_MotorData_s motor_presets[] = {
        [MOTOR_M2006] = {
            .motor_type = MOTOR_M2006,
            .rs = M2006_MOTOR_RS,
            .ls = M2006_MOTOR_LS,
            .pole_pairs = M2006_MOTOR_POLE_PAIRS,
            .current_controller_cross_freq = M2006_CURRENT_CONTROLLER_CROSS_FREQ,
            .iq_target_ramp_acc_rate = M2006_IQ_TARGET_RAMP_ACC_RATE,
            .iq_target_ramp_dec_rate = M2006_IQ_TARGET_RAMP_DEC_RATE,
        },
        [MOTOR_M3508] = {
            .motor_type = MOTOR_M3508,
            .rs = M3508_MOTOR_RS,
            .ls = M3508_MOTOR_LS,
            .pole_pairs = M3508_MOTOR_POLE_PAIRS,
            .current_controller_cross_freq = M3508_CURRENT_CONTROLLER_CROSS_FREQ,
            .iq_target_ramp_acc_rate = M3508_IQ_TARGET_RAMP_ACC_RATE,
            .iq_target_ramp_dec_rate = M3508_IQ_TARGET_RAMP_DEC_RATE,
        },
    };
    __DMB();
    const Foc_MotorType_e motor_type = flash_request.motor_type;
    Foc_FlashParams_s *params = &flash_request.params;
    *params = (Foc_FlashParams_s){
        .magic = FLASH_MAGIC,
        .version = FLASH_VERSION,
        .size = sizeof(*params),
        .tx_id = Can1.tx_id,
        .rx_id = Can1.rx_id,
        .motor_data = motor_type == MOTOR_UNKNOW ? Foc.motor_data : motor_presets[motor_type],
    };
    if (motor_type == MOTOR_UNKNOW) {
        params->encoder_params = Foc.encoder.flash;
        params->encoder_calib_valid = 1U;
    }
    params->crc32 = FocAlg_Crc32_Calc(params, offsetof(Foc_FlashParams_s, crc32));
    __DMB();
    flash_request.state = APP_FLASH_WRITING;
}

void FocApp_DisableOutput(void) {
    Foc.duty[0] = 0.5f;
    Foc.duty[1] = 0.5f;
    Foc.duty[2] = 0.5f;

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static uint8_t encoder_cali_cnt = 0;
static void FocApp_EncoderCalibrate() {
    FocBsp_BlueLedON();
    FocBsp_GreenLedOFF();

    Foc.theta_e += ENCODER_CALIB_OMEGA * (1 / 20000.f);
    if (Foc.theta_e > 2 * PI) Foc.theta_e -= 2 * PI;
    else if (Foc.theta_e < 0) Foc.theta_e += 2 * PI;

    float voltage_alphabeta[2];
    FocAlg_DecoupleVoltageVector(ENCODER_CALIB_OPENLOOP_VOLTAGE, Foc.theta_e, voltage_alphabeta);
    FocAlg_Spwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);

    if (encoder_cali_cnt == 9) {
        Foc.encoder.is_calibrated = FocAlg_HallEncoder_Calib(&Foc.encoder, Adc.raw_data.encoder_raw, Foc.theta_e);
    }
    encoder_cali_cnt = (encoder_cali_cnt > 9) ? 0 : encoder_cali_cnt + 1;
}

static volatile float debug_uncomp_theta_e = 0.f;
static void FocApp_EncoderUpdate() {
    FocAlg_HallEncoder_Calc(&Foc.encoder, Adc.raw_data.encoder_raw);
    // 当前编码器标定和PLL使用电角度，PLL输出实际为电角速度
    Foc.fdb_omega_e = Foc.encoder.pll.omega_e_hat;
    Foc.fdb_omega_m = Foc.fdb_omega_e / Foc.motor_data.pole_pairs;
    Foc.fdb_rpm = Foc.fdb_omega_m / DOUBLE_PI * 60.f;
    Foc.fdb_erpm = Foc.fdb_omega_e / DOUBLE_PI * 60.f;
    float fdb_theta_e = Foc.encoder.pll.theta_e_hat;
    while (fdb_theta_e < 0 || fdb_theta_e > DOUBLE_PI) {
        if (fdb_theta_e < 0) fdb_theta_e += DOUBLE_PI;
        else if (fdb_theta_e > DOUBLE_PI) fdb_theta_e -= DOUBLE_PI;
    }
    debug_uncomp_theta_e =  Foc.fdb_omega_e;
    Foc.fdb_theta_e = FocAlg_HallEncoder_DelayComp_Calc(&Foc.encoder.delay_comp, Foc.encoder.theta_e_hat, Foc.fdb_omega_e);
    Foc.fdb_theta_m += Foc.encoder.pll.theta_e_delta / Foc.motor_data.pole_pairs;
    if (Foc.fdb_theta_m >= DOUBLE_PI) Foc.fdb_theta_m -= DOUBLE_PI;
    else if (Foc.fdb_theta_m < 0) Foc.fdb_theta_m += DOUBLE_PI;
}

static void FocApp_Update() {
    // update feedback
    Foc.vbus = Adc.vbus;
    Foc.mos_temp = Adc.mos_temp;
    memcpy(&Foc.phase_current, &Adc.phase_current, sizeof(float) * 3);
    memcpy(&Foc.phase_voltage, &Adc.phase_voltage, sizeof(float) * 3);
#ifdef AUTO_KIRCHHOFF
    memcpy(&Foc.phase_current_kirchhoff, &Adc.phase_current_kirchhoff, sizeof(float) * 3);
#endif

    // update target
    Foc.openloop_target_omega_e = debug_target_omega_e;
    Foc.openloop_VF_target_voltage = debug_target_voltage;
    Foc.openloop_IF_target_id = debug_target_id;
    Foc.openloop_IF_target_iq = debug_target_iq;
}

static void FocApp_UpdateDqFeedback(void) {
    FocAlg_ClarkeTrans(Foc.phase_current, Foc.fdb_i_alphabeta);
    FocAlg_ClarkeTrans(Foc.phase_voltage, Foc.fdb_u_alphabeta);
#ifdef AUTO_KIRCHHOFF
    FocAlg_ClarkeTrans(Foc.phase_current_kirchhoff, Foc.fdb_i_alphabeta_kirchhoff);
#endif
    FocApp_EncoderUpdate();
    FocAlg_ParkTrans(Foc.fdb_theta_e, Foc.fdb_i_alphabeta, Foc.fdb_i_dq);
#ifdef AUTO_KIRCHHOFF
    FocAlg_ParkTrans(Foc.fdb_theta_e, Foc.fdb_i_alphabeta_kirchhoff, Foc.fdb_i_dq_kirchhoff);
#endif
}

void FocApp_InjectSvpwm_VFOpenLoop(void) {
    Foc.omega_e = Foc.openloop_target_omega_e;
    Foc.theta_e += Foc.omega_e * (1 / 20000.f);
    if (Foc.theta_e > 2 * PI) Foc.theta_e -= 2 * PI;
    else if (Foc.theta_e < 0) Foc.theta_e += 2 * PI;

    float voltage_alphabeta[2];
    FocAlg_DecoupleVoltageVector(Foc.openloop_VF_target_voltage, Foc.theta_e, voltage_alphabeta);
    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

void FocApp_Spwm_VFOpenLoop(void) {
    Foc.omega_e = Foc.openloop_target_omega_e;
    Foc.theta_e += Foc.omega_e * (1 / 20000.f);
    if (Foc.theta_e > 2 * PI) Foc.theta_e -= 2 * PI;
    else if (Foc.theta_e < 0) Foc.theta_e += 2 * PI;

    float voltage_alphabeta[2];
    FocAlg_DecoupleVoltageVector(Foc.openloop_VF_target_voltage, Foc.theta_e, voltage_alphabeta);
    FocAlg_Spwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static void FocApp_ControllerParamsUpdate(Foc_s *foc) {
    float kp = foc->motor_data.current_controller_cross_freq * DOUBLE_PI * foc->motor_data.ls;
    float ki = foc->motor_data.current_controller_cross_freq * DOUBLE_PI * foc->motor_data.rs;
    if (foc->vbus <= 0.f || kp <= 0.f || ki <= 0.f) return;

    foc->id_controller.kp = kp;
    foc->id_controller.ki = ki;
    foc->id_controller.ka = 1 / foc->id_controller.kp;
    foc->id_controller.out_max = foc->vbus * INV_SQRT3 * 0.9f;
    foc->id_controller.error_sum_max = foc->id_controller.out_max / foc->id_controller.ki;

    foc->iq_controller.kp = kp;
    foc->iq_controller.ki = ki;
    foc->iq_controller.ka = 1 / foc->iq_controller.kp;
    foc->iq_controller.out_max = foc->vbus * INV_SQRT3 * 0.9f;
    foc->iq_controller.error_sum_max = foc->iq_controller.out_max / foc->iq_controller.ki;
}

void FocApp_IfOpenLoop(void) {
    FocAlg_VoltageCurrentConstructOpenLoop(&Foc);

    Foc.omega_e = Foc.openloop_target_omega_e;
    Foc.theta_e += Foc.omega_e * (1 / 20000.f);
    if (Foc.theta_e > 2 * PI) Foc.theta_e -= 2 * PI;
    else if (Foc.theta_e < 0) Foc.theta_e += 2 * PI;

    float i_dq[2] = {Foc.openloop_IF_target_id, Foc.openloop_IF_target_iq};
    float voltage_dq[2], voltage_alphabeta[2];

    voltage_dq[0] = FocAlg_BackCalcPIController_Calc(&Foc.id_controller, i_dq[0], Foc.fdb_i_dq[0]);
    voltage_dq[1] = FocAlg_BackCalcPIController_Calc(&Foc.iq_controller, i_dq[1], Foc.fdb_i_dq[1]);
    FocAlg_DqCurrentCrossCouplingFeedforward(Foc.omega_e, Foc.motor_data.ls,
        Foc.motor_data.ls, Foc.fdb_i_dq, voltage_dq);
    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(Foc.theta_e, voltage_dq, voltage_alphabeta);

    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static void FocApp_ZeroTorque() {
    FocApp_UpdateDqFeedback();

    float voltage_dq[2], voltage_alphabeta[2];

    Foc.target_i_dq[0] = 0.f;
    Foc.target_i_dq[1] = 0.f;

#ifdef AUTO_KIRCHHOFF
    voltage_dq[0] = FocAlg_BackCalcPIController_Calc(&Foc.id_controller, Foc.target_i_dq[0], Foc.fdb_i_dq_kirchhoff[0]);
    voltage_dq[1] = FocAlg_BackCalcPIController_Calc(&Foc.iq_controller, Foc.target_i_dq[1], Foc.fdb_i_dq_kirchhoff[1]);
#elif
    voltage_dq[0] = FocAlg_BackCalcPIController_Calc(&Foc.id_controller, Foc.target_i_dq[0], Foc.fdb_i_dq[0]);
    voltage_dq[1] = FocAlg_BackCalcPIController_Calc(&Foc.iq_controller, Foc.target_i_dq[1], Foc.fdb_i_dq[1]);
#endif
    FocAlg_DqCurrentCrossCouplingFeedforward(Foc.fdb_omega_e, Foc.motor_data.ls, Foc.motor_data.ls,
        Foc.fdb_i_dq, voltage_dq);

    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(Foc.fdb_theta_e, voltage_dq, voltage_alphabeta);

    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static void FocApp_TorqueControl(float iq) {
    FocApp_UpdateDqFeedback();

    float voltage_dq[2], voltage_alphabeta[2];

    Foc.target_i_dq[0] = 0.f;
    Foc.target_i_dq[1] = FocAlg_TargetRamper_Calc(&Foc.iq_ramper, iq);

#ifdef AUTO_KIRCHHOFF
    voltage_dq[0] = FocAlg_BackCalcPIController_Calc(&Foc.id_controller, Foc.target_i_dq[0], Foc.fdb_i_dq_kirchhoff[0]);
    voltage_dq[1] = FocAlg_BackCalcPIController_Calc(&Foc.iq_controller, Foc.target_i_dq[1], Foc.fdb_i_dq_kirchhoff[1]);
#elif
    voltage_dq[0] = FocAlg_BackCalcPIController_Calc(&Foc.id_controller, Foc.target_i_dq[0], Foc.fdb_i_dq[0]);
    voltage_dq[1] = FocAlg_BackCalcPIController_Calc(&Foc.iq_controller, Foc.target_i_dq[1], Foc.fdb_i_dq[1]);
#endif
    FocAlg_DqCurrentCrossCouplingFeedforward(Foc.fdb_omega_e, Foc.motor_data.ls,
        Foc.motor_data.ls, Foc.fdb_i_dq, voltage_dq);

    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(Foc.fdb_theta_e, voltage_dq, voltage_alphabeta);

    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static uint8_t foc_boot_finished = 0;
static void FocApp_BeepStartUpCharm() {
    FocApp_UpdateDqFeedback();

    float voltage_dq[2], voltage_alphabeta[2];

    voltage_dq[0] = 0.0f;
    voltage_dq[1] = FocApp_Hfi_BootChime(&foc_boot_finished, MOTOR_DT);

    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(Foc.fdb_theta_e, voltage_dq, voltage_alphabeta);

    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(Foc.fdb_theta_e, voltage_dq, voltage_alphabeta);

    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
}

static void FocApp_BeepError(void) {
    float voltage_dq[2] = {0.0f, FocAlg_Hfi_AlarmChime(MOTOR_DT)};
    float voltage_alphabeta[2];

    FocAlg_DqVoltageVectorClamp(&Foc, voltage_dq);
    FocAlg_InvParkTrans(0.0f, voltage_dq, voltage_alphabeta);
    FocAlg_ZeroInjectSvpwm(&Foc, voltage_alphabeta);

    BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);
    BspTimer_RecoverPWM();
}

static void FocApp_ClearController() {
    FocAlg_BackCalaPIController_Clear(&Foc.iq_controller);
    FocAlg_BackCalaPIController_Clear(&Foc.id_controller);
    FocAlg_BackCalaPIController_Clear(&Foc.velocity_controller);
    FocAlg_TargetRamper_Clear(&Foc.iq_ramper);
    FocAlg_TargetRamper_Clear(&Foc.velocity_target_ramper);
}

static volatile float fdb_smooth_rpm = 0.f;

static void FocApp_UpdateSpeed(void) {
    const float raw_rpm = Foc.fdb_rpm;
    const float smooth_rpm = FocAlg_FirstOrderLowPassFilter_Calc(&Foc.speed_lowpass_filter, raw_rpm);
    const float speed_rpm = fabsf(smooth_rpm);
    const float blend_start_rpm = 2000.f;
    const float blend_full_rpm = 4000.f;
    const float filtered_weight = FocMath_Clamp(
        (speed_rpm - blend_start_rpm) / (blend_full_rpm - blend_start_rpm), 0.f, 1.f);

    if (filtered_weight > 0.f && Foc.encoder.error_code == 0U) {
        const float f0_hz = speed_rpm / 60.f;
        const float notch_rpm = FocAlg_NotchFilter_UpdateFreqCalc(&Foc.speed_notch_filter, raw_rpm, f0_hz);
        const float filtered_rpm = FocAlg_FirstOrderLowPassFilter_Calc(&Foc.speed_filter, notch_rpm);
        fdb_smooth_rpm = (1.f - filtered_weight) * raw_rpm + filtered_weight * filtered_rpm;
    } else {
        // 重新投入时用当前转速填充滤波历史。
        Foc.speed_notch_filter.is_init = false;
        Foc.speed_filter.is_init = false;
        fdb_smooth_rpm = raw_rpm;
    }
}

void FocApp_UpdateLowFreqData(void) {
    BspAdc_UpdateMosTemp();
    // 初始化/故障恢复期间也累计通信超时，避免恢复后执行已经过期的命令。
    BspCan_Daemon_Update(&Can1);

    const bool report_speed = foc_boot_finished != 0;
    if (report_speed) {
        FocBsp_BlueLedOFF();
        FocBsp_GreenLedBlink(Can1.tx_id & 0xFF, 0.001f);

        FocApp_UpdateSpeed();
        FocComm_DecodeCmd(&Foc, Can1.rx_buf);
    } else {
        fdb_smooth_rpm = 0.f;
    }

    // 启动完成前持续上报零转速，避免主控保留上一帧转速。
    FocComm_Transmit(&Foc, fdb_smooth_rpm, report_speed);

    /* TIM2 中断：Shell 有界、非阻塞轮询，启动校准期间也可查询。 */
    ShellPort_Poll();
}

// 1KHz 慢环
static uint8_t slowloop_cnt = 0;
void FocApp_SlowLoop(void) {
    Foc.target_i_dq[0] = 0.f;
    Foc.target_i_dq[1] = 0.f;

    if (!foc_boot_finished) {
        Foc.openloop_cnt = 0;
        Foc.is_velocity_controlled = false;
    } else if (Foc.is_velocity_controlled) {

    }else {
        if (Foc.openloop_cnt < OPENLOOP_CNT) Foc.openloop_cnt++;
        else Foc.is_velocity_controlled = true;
    }

    FocApp_ControllerParamsUpdate(&Foc);
}

/*-------------命令状态机--------------*/

void Run_State_Selftest(void) {
    foc_run_state.state = APP_RUN_SELFTEST;
    foc_run_state.event = APP_RUN_EVENT_SELFTEST;

#if PWM_HW_TEST
    if (!Foc.encoder.is_calibrated) {
        Foc.encoder.error_code = 0U;
        foc_run_state.event = APP_RUN_EVENT_SELFTEST_DONE;
        return;
    }
#else
    if (!Foc.encoder.is_calibrated) {
        FocApp_EncoderCalibrate();
        if (!Foc.encoder.is_calibrated) return;
    }
#endif

#if !PWM_HW_TEST
    if (Foc.flash_params.encoder_calib_valid != 1U) {
        BspTimer_DisablePWM();
        FocApp_DisableOutput();
        foc_run_state.event = APP_RUN_EVENT_SELFTEST_DONE;
    } else if (!foc_boot_finished) {
        FocApp_BeepStartUpCharm();
    } else {
        foc_run_state.event = APP_RUN_EVENT_SELFTEST_DONE;
    }
#else
    foc_run_state.event = APP_RUN_EVENT_SELFTEST_DONE;
#endif
}

void Run_State_Standby(void) {
    foc_run_state.state = APP_RUN_STBY;

#if !PWM_HW_TEST
    if (Foc.flash_params.encoder_calib_valid != 1U || flash_request.state == APP_FLASH_FAILED) {
        FocApp_UpdateDqFeedback();
        foc_run_state.event = APP_RUN_EVENT_STBY;
        return;
    }
#else
    if (flash_request.state == APP_FLASH_FAILED) {
        foc_run_state.event = APP_RUN_EVENT_STBY;
        return;
    }
#endif

    FocApp_ZeroTorque();

    if (Can1.is_time_out) {
        foc_run_state.event = APP_RUN_EVENT_STBY;
    }
    else {
        foc_run_state.event = APP_RUN_EVENT_RECV_CMD;
    }
}

void Run_State_Active(void) {
    foc_run_state.state = APP_RUN_ACTIVE;

    if (Can1.is_time_out) {
        FocAlg_TargetRamper_Clear(&Foc.iq_ramper);
        FocApp_ZeroTorque();

        foc_run_state.event = APP_RUN_EVENT_CMD_TIMEOUT;
    }
    else {
        if (slowloop_cnt == 0) {
            FocApp_SlowLoop();
        }
        slowloop_cnt = (slowloop_cnt > 19) ? 0 : slowloop_cnt + 1;

        FocApp_TorqueControl(Foc.cmd_target.current);

        foc_run_state.event = APP_RUN_EVNET_ACTIVE;
    }
}

void Run_State_Flash(void) {
    if (foc_run_state.state != APP_RUN_FLASH) {
        foc_run_state.state = APP_RUN_FLASH;
        foc_run_state.event = APP_RUN_EVENT_FLASH;

        FocApp_ClearController();
        FocApp_DisableOutput();
        BspTimer_DisablePWM();

        FocApp_FlashPrepareWrite();
    }

    FocApp_UpdateDqFeedback();
    if (flash_request.state != APP_FLASH_COMPLETE) return;
    __DMB();

    const bool saved = flash_request.result == BSP_FLASH_OK;
    if (saved) {
        Foc.flash_params = flash_request.params;
        if (Foc.error_code == 0) BspTimer_RecoverPWM();
    }
    foc_run_state.event = APP_RUN_EVNET_FLASH_WRITE_DONE;
    if (saved && !foc_boot_finished) {
        foc_run_state.event = APP_RUN_EVENT_SELFTEST;
    }
    flash_request.state = saved ? APP_FLASH_SAVED : APP_FLASH_FAILED;
}

// 任意异常跳转都会回到Run_State_Standby进入失能状态
static StateFunc const runStateFuncTable[APP_RUN_EVENT_COUNT][APP_RUN_STATE_COUNT] = {
    /* Current State:                           SELFTEST               STBY              ACTIVE           FLASH    */
    /* APP_RUN_EVENT_SELFTEST        */ {Run_State_Selftest, Run_State_Standby, Run_State_Standby, Run_State_Selftest},
    /* APP_RUN_EVENT_SELFTEST_DONE   */ {Run_State_Standby,  Run_State_Standby, Run_State_Standby, Run_State_Standby},
    /* APP_RUN_EVENT_RECV_CMD        */ {Run_State_Standby,  Run_State_Active,  Run_State_Standby, Run_State_Standby},
    /* APP_RUN_EVENT_STBY            */ {Run_State_Standby,  Run_State_Standby, Run_State_Standby, Run_State_Standby},
    /* APP_RUN_EVNET_ACTIVE          */ {Run_State_Standby,  Run_State_Standby, Run_State_Active,  Run_State_Standby},
    /* APP_RUN_EVENT_CMD_TIMEOUT     */ {Run_State_Standby,  Run_State_Standby, Run_State_Standby, Run_State_Standby},
    /* APP_RUN_EVENT_FLASH           */ {Run_State_Standby,  Run_State_Standby, Run_State_Standby, Run_State_Flash  },
    /* APP_RUN_EVENT_FLASH_WRITE     */ {Run_State_Flash,    Run_State_Flash,   Run_State_Standby, Run_State_Standby},
    /* APP_RUN_EVNET_FLASH_WRITE_DONE*/ {Run_State_Standby,  Run_State_Standby, Run_State_Standby, Run_State_Standby},
};

static void Foc_RunStateMachineRuntime(void) {
    runStateFuncTable[foc_run_state.event][foc_run_state.state]();
}

/*--------------主状态机--------------*/

static void FocApp_UpdateEncoderDisconnect(void) {
    if (FocAlg_HallEncoder_DisconnectDaemon_Check(&Foc.encoder, Adc.raw_data.encoder_raw) &&
        (Foc.encoder.error_code & ENCODER_DISCONNECT_ERROR) == 0) {
        Foc.encoder.error_code |= ENCODER_DISCONNECT_ERROR;
        FocAlg_HallEncoder_ResetFeedback(&Foc.encoder);
    }
}

static uint16_t over_current_cnt = 0;
static void FocApp_UpdateErrorCode(void) {
    uint8_t error_code = 0;

    FocApp_UpdateEncoderDisconnect();
    if (foc_boot_finished && (FOCMATH_ABS(Foc.fdb_i_dq[0]) > OVER_CURRENT || FOCMATH_ABS(Foc.fdb_i_dq[1]) > OVER_CURRENT)) {
        over_current_cnt += 1;
        if (over_current_cnt >= (OVER_CURRENT_US + 49U) / 50U) {
            error_code |= E_OVER_CURRENT;
        }
    }else if (over_current_cnt > 0) {
        if (over_current_cnt < 10) over_current_cnt = 0;
        else over_current_cnt -= 10;
    }
    if (Adc.vbus > OVLO) error_code |= E_OVER_VOLTAGE;
    if (Adc.vbus < UVLO) error_code |= E_UNDER_VOLTAGE;
    if (Adc.mos_temp > OVER_TEMP) error_code |= E_OVER_TEMPERATURE;
    if (FOCMATH_ABS(Foc.fdb_rpm) > MAX_MECH_RPM) error_code |= E_OVER_VELOCITY;
    if (Foc.encoder.error_code != 0) error_code |= E_ENCODER_ERROR;

    Foc.error_code = error_code;
}

void State_Reset(void) {
    if (foc_state.state != APP_STATE_RESET) {
        BspTimer_DisablePWM();
        FocApp_DisableOutput();
        Foc.align_cnt = 0;
        foc_boot_finished = 0;
    }
    foc_state.state = APP_STATE_RESET;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    FocBsp_GreenLedON();
    FocBsp_BlueLedON();

    foc_state.event = APP_EVENT_RESET;
    switch (flash_request.state) {
        case APP_FLASH_IDLE:
            if (Foc.flash_params.motor_data.motor_type != MOTOR_UNKNOW) {
                Foc.motor_data = Foc.flash_params.motor_data;
                foc_state.event = APP_EVENT_RESET_DONE;
            }
            break;
        case APP_FLASH_PENDING:
            FocApp_FlashPrepareWrite();
            break;
        case APP_FLASH_COMPLETE:
            __DMB();
            if (flash_request.result == BSP_FLASH_OK) {
                Foc.flash_params = flash_request.params;
                Foc.motor_data = Foc.flash_params.motor_data;
                foc_state.event = APP_EVENT_RESET_DONE;
                flash_request.state = APP_FLASH_SAVED;
            }else {
                flash_request.state = APP_FLASH_FAILED;
            }
            break;
        default:
            break;
    }
}

void State_Init(void) {
    // 下方会重置编码器和启动标志；每次初始化都必须重新经过自检。
    foc_run_state.state = APP_RUN_SELFTEST;
    foc_run_state.event = APP_RUN_EVENT_SELFTEST;
    encoder_cali_cnt = 0;
    slowloop_cnt = 0;

    if (foc_state.state == APP_STATE_FAULT) {
        Foc.align_cnt = 0; // 复位cnt重新对齐
    }

    foc_state.state = APP_STATE_INIT;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    FocBsp_BlueLedON();
    FocBsp_GreenLedOFF();

    Foc.cmd_target.current = 0;
    Foc.cmd_target.rpm = 0;
    Foc.error_code = 0;

    Foc.theta_e = 0;
    Foc.omega_e = 0.f;
    Foc.fdb_theta_m = 0.f;
    foc_boot_finished = 0;
    Foc.is_velocity_controlled = false;
    Foc.openloop_cnt = 0;
    Foc.dt = MOTOR_DT;

    Foc_MotorData_s* motor_data = &Foc.motor_data;

    FocAlg_HallEncoder_Init(&Foc.encoder,
        2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI,
        PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI,
        (1 / (2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI)),
        MOTOR_DT,
        MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs,
        ((MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs) / (PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI)));
    FocAlg_HallEncoder_DelayComp_Init(&Foc.encoder.delay_comp,
        true, SPEED_COMP_START_SPEED_RPM, SPEED_COMP_FULL_SPEED_RPM,
        SPEED_COMP_DELAY_US, motor_data->pole_pairs);
    FocAlg_HallEncoder_DisconnectDaemon_Init(&Foc.encoder.disconnect_daemon, 50);
    FocAlg_HallEncoder_ApplyCalibration(&Foc);

    FocAlg_BackCalcPIController_Init(&Foc.id_controller,
        motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->ls,
        motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->rs,
        (1 / (motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->rs)),
        Foc.dt, Foc.vbus * INV_SQRT3 * 0.9f,
        Foc.vbus * INV_SQRT3 * 0.9f / (motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->rs));
    FocAlg_BackCalcPIController_Init(&Foc.iq_controller,
        motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->ls,
        motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->rs,
        (1 / (motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->ls)),
        Foc.dt, Foc.vbus * INV_SQRT3 * 0.9f,
    Foc.vbus * INV_SQRT3 * 0.9f / (motor_data->current_controller_cross_freq * DOUBLE_PI * motor_data->rs));
    FocAlg_BackCalcPIController_Init(&Foc.velocity_controller,
        0.005f, 0.02f, 1.0f / 0.05f, SPEED_LOOP_DT, 10.0f, 10.0f / 0.05f);
        FocAlg_TargetRamper_Init(&Foc.velocity_target_ramper, MAX_MECH_ACC_RPM_PER_S / 60.f * DOUBLE_PI * motor_data->pole_pairs,
    MAX_MECH_ACC_RPM_PER_S / 60.f * DOUBLE_PI * motor_data->pole_pairs,
        SPEED_LOOP_DT, 0.f);

    FocAlg_PllEEMF_Init(&Foc.pll_eemf_observer, motor_data->rs, motor_data->ls, Foc.dt,
        2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI, PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI,
        (1 / (2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI)), MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs,
        ((MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs) / (PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI)), // Imax保证稳态纯I输出也有OutMax的输出
        (1 - expf(-DOUBLE_PI * PLL_OMEGA_FILET_FREQ * MOTOR_DT)));
    FocAlg_SmoEEMF_Init(&Foc.smo_eemf_observer, motor_data->rs, motor_data->ls, Foc.dt,
        8.6f, 4.f);
    FocAlg_PllSmoEEMF_Init(&Foc.pll_smo_eemf_observer, motor_data->rs, motor_data->ls, Foc.dt, 8.6f, 4.f,
        2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI, PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI,
        (1 / (2 * PLL_ZETA * PLL_FREQ * DOUBLE_PI)), MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs,
        ((MAX_MECH_RPM / 60 * DOUBLE_PI * motor_data->pole_pairs) / (PLL_FREQ * PLL_FREQ * DOUBLE_PI * DOUBLE_PI))); // Imax保证稳态纯I输出也有OutMax的输出)

    FocAlg_FirstOrderLowPassFilter_Init(&Foc.speed_lowpass_filter,
        SPEED_FILTER_CUTOFF_FREQ, SPEED_LOOP_DT);
    FocAlg_FirstOrderLowPassFilter_Init(&Foc.speed_filter,
        SPEED_FILTER_FDB_CUTOFF_FREQ, SPEED_LOOP_DT);
    FocAlg_NotchFilter_Init(&Foc.speed_notch_filter, 100, 10, SPEED_LOOP_FREQ);

    FocAlg_TargetRamper_Init(&Foc.iq_ramper, motor_data->iq_target_ramp_acc_rate,
        motor_data->iq_target_ramp_dec_rate, MOTOR_DT, 0);

    foc_state.event = APP_EVENT_INIT_DONE;
}

void State_Ready(void) {
    foc_state.state = APP_STATE_READY;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    FocBsp_BlueLedON();
    FocBsp_GreenLedOFF();

    if (flash_request.state == APP_FLASH_PENDING) {
        foc_state.event = APP_EVENT_RESET;
        return;
    }

    FocApp_UpdateErrorCode();
    if (Foc.encoder.error_code & ENCODER_DISCONNECT_ERROR) {
        foc_state.event = APP_EVENT_FAULT;
    }else if ((Foc.error_code & (E_OVER_VOLTAGE | E_UNDER_VOLTAGE | E_OVER_TEMPERATURE)) == 0) {
        BspTimer_EnablePWM();
        foc_state.event = APP_EVENT_APP_ON;
    }else {
        foc_state.event = APP_EVENT_APP_OFF;
    }
}

void State_Calib(void) {
    foc_state.state = APP_STATE_CALIB;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    FocBsp_BlueLedON();
    FocBsp_GreenLedOFF();

    if (flash_request.state == APP_FLASH_PENDING) {
        foc_state.event = APP_EVENT_RESET;
        return;
    }

    FocApp_UpdateErrorCode();
    if ((Foc.error_code & (E_OVER_VOLTAGE | E_UNDER_VOLTAGE | E_OVER_TEMPERATURE)) != 0 ||
        (Foc.encoder.error_code & ENCODER_DISCONNECT_ERROR) != 0) {
        foc_state.event = APP_EVENT_FAULT;
        return;
    }

    if (Adc.is_calibrated) {
        foc_state.event = APP_EVENT_CALIB_DONE;
        return;
    }else {
        FocApp_DisableOutput();

        if (Adc.raw_data.calib_cnt > CALIB_CNT) {
            Adc.raw_data.current_adc_offset[0] = (uint16_t)((float)Adc.raw_data.current_adc_offset[0] / CALIB_CNT);
            Adc.raw_data.current_adc_offset[1] = (uint16_t)((float)Adc.raw_data.current_adc_offset[1] / CALIB_CNT);
            Adc.raw_data.current_adc_offset[2] = (uint16_t)((float)Adc.raw_data.current_adc_offset[2] / CALIB_CNT);

            Adc.is_calibrated = true;

            foc_state.event = APP_EVENT_CALIB_DONE;
        }else {
            Adc.raw_data.current_adc_offset[0] += Adc.raw_data.current_raw[0];
            Adc.raw_data.current_adc_offset[1] += Adc.raw_data.current_raw[1];
            Adc.raw_data.current_adc_offset[2] += Adc.raw_data.current_raw[2];

            Adc.raw_data.calib_cnt++;

            foc_state.event = APP_EVENT_CALIB;
        }
    }
}

void State_Align(void) {
    foc_state.state = APP_STATE_ALIGN;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    FocBsp_BlueLedON();
    FocBsp_GreenLedOFF();

    if (flash_request.state == APP_FLASH_PENDING) {
        foc_state.event = APP_EVENT_RESET;
        return;
    }

    FocApp_UpdateErrorCode();
    if ((Foc.error_code & (E_OVER_VOLTAGE | E_UNDER_VOLTAGE | E_OVER_TEMPERATURE)) != 0 ||
        (Foc.encoder.error_code & ENCODER_DISCONNECT_ERROR) != 0) {
        foc_state.event = APP_EVENT_FAULT;
        return;
    }

    if (Foc.align_cnt < ALIGN_CNT) {
        float u_alphabeta[2] = {ALIGN_VOLTAGE, 0.f}; // d对齐
        // float u_alphabeta[2] = {0.f, ALIGN_VOLTAGE}; // q对齐

        FocAlg_VoltageCurrentConstructOpenLoop(&Foc);
        FocAlg_ZeroInjectSvpwm(&Foc, u_alphabeta);

        BspTimer_SetDuty(Foc.duty[0], Foc.duty[1], Foc.duty[2]);

        Foc.align_cnt++;
        foc_state.event = APP_EVENT_ALIGN;
    }else {
        foc_state.event = APP_EVENT_ALIGN_DONE;
    }
}

void State_Run(void) {
    foc_state.state = APP_STATE_RUN;

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();

    // 写入期间保持 PWM 关断，写完后先检查故障再恢复输出。
    if (flash_request.state != APP_FLASH_WRITING) {
        FocApp_UpdateErrorCode();
        const bool finishing_flash = foc_run_state.state == APP_RUN_FLASH &&
                                     foc_run_state.event == APP_RUN_EVENT_FLASH;
        if (Foc.error_code != 0 && !finishing_flash) {
            foc_state.event = APP_EVENT_FAULT;
            return;
        }
    }

    if (flash_request.state == APP_FLASH_PENDING) {
        __DMB();
        if (flash_request.motor_type != MOTOR_UNKNOW) {
            foc_state.event = APP_EVENT_RESET;
            return;
        }
        if (foc_run_state.state == APP_RUN_STBY) {
            foc_run_state.event = APP_RUN_EVENT_FLASH_WRITE;
        }else {
            flash_request.result = BSP_FLASH_BAD_CONTEXT;
            flash_request.state = APP_FLASH_FAILED;
        }
    }

#if PWM_HW_TEST
    FocApp_InjectSvpwm_VFOpenLoop();
#else
    Foc_RunStateMachineRuntime();
#endif

    foc_state.event = Foc.error_code == 0 ? APP_EVENT_RUN : APP_EVENT_FAULT;
}

static uint32_t fault_cnt = 0;
static uint16_t encoder_alarm_clear_cnt = 0;
void State_Fault(void) {
    foc_state.state = APP_STATE_FAULT;
    if (flash_request.state == APP_FLASH_PENDING) {
        flash_request.result = BSP_FLASH_BAD_CONTEXT;
        flash_request.state = APP_FLASH_FAILED;
    }

    BspAdc_UpdateData(Foc.duty);
    FocApp_Update();
    FocApp_UpdateEncoderDisconnect();

    bool encoder_disconnected = (Foc.encoder.error_code & ENCODER_DISCONNECT_ERROR) != 0;
    uint8_t encoder_errors = Foc.encoder.error_code & (uint8_t)~ENCODER_DISCONNECT_ERROR;
    bool encoder_recovered = !encoder_disconnected;
    if (encoder_disconnected) {
        Foc.error_code |= E_ENCODER_ERROR;
        const FocAlg_HallEncoder_DisconnectDaemon_s* daemon = &Foc.encoder.disconnect_daemon;
        const uint8_t max_low_cnt = ENCODER_DISCONNECT_WINDOW_SIZE - ENCODER_DISCONNECT_RECOVERY_HIGH_CNT;
        encoder_recovered = daemon->is_full && daemon->low_cnt[0] <= max_low_cnt && daemon->low_cnt[1] <= max_low_cnt;
        if (!encoder_recovered && Foc.encoder.pll.is_angle_initialized) {
            FocAlg_HallEncoder_ResetFeedback(&Foc.encoder);
        }
    }

    FocBsp_BlueLedOFF();
    FocBsp_GreenLedOFF();

    Foc.cmd_target.current = 0;
    Foc.cmd_target.rpm = 0;
    Foc.target_i_dq[0] = 0.f;
    Foc.target_i_dq[1] = 0.f;

    // 故障期间仍刷新采样变换，不能继续使用进入故障前的 alpha/beta 电流。
    FocAlg_ClarkeTrans(Foc.phase_current, Foc.fdb_i_alphabeta);
    FocAlg_ClarkeTrans(Foc.phase_voltage, Foc.fdb_u_alphabeta);
#ifdef AUTO_KIRCHHOFF
    FocAlg_ClarkeTrans(Foc.phase_current_kirchhoff, Foc.fdb_i_alphabeta_kirchhoff);
#endif
    if (encoder_recovered && encoder_errors == 0 && Foc.encoder.is_calibrated) {
        FocApp_EncoderUpdate();
    } else {
        // 编码器失效时转速和角度无效，电流按固定零角度坐标系显示。
        Foc.fdb_omega_e = 0.f;
        Foc.fdb_omega_m = 0.f;
        Foc.fdb_rpm = 0.f;
        Foc.fdb_erpm = 0.f;
        Foc.fdb_theta_e = 0.f;
        Foc.fdb_theta_m = 0.f;
    }
    FocAlg_ParkTrans(Foc.fdb_theta_e, Foc.fdb_i_alphabeta, Foc.fdb_i_dq);
#ifdef AUTO_KIRCHHOFF
    FocAlg_ParkTrans(Foc.fdb_theta_e, Foc.fdb_i_alphabeta_kirchhoff, Foc.fdb_i_dq_kirchhoff);
#endif

    // 闭环控制器已停用，清掉历史目标、积分和电压输出，仅刷新测量反馈。
    FocApp_ClearController();

    Foc.id_controller.fdb = Foc.fdb_i_dq[0];
    Foc.iq_controller.fdb = Foc.fdb_i_dq[1];
    Foc.velocity_controller.fdb = Foc.fdb_omega_e;
    Foc.id_controller.error = -Foc.id_controller.fdb;
    Foc.iq_controller.error = -Foc.iq_controller.fdb;
    Foc.velocity_controller.error = -Foc.velocity_controller.fdb;

    bool fault_limits_ok = Adc.vbus < OVLO && Adc.vbus > UVLO && Adc.mos_temp < OVER_TEMP
        && FOCMATH_ABS(Foc.fdb_rpm) < MAX_MECH_RPM
        && !(FOCMATH_ABS(Foc.fdb_i_dq[0]) > OVER_CURRENT || FOCMATH_ABS(Foc.fdb_i_dq[1]) > OVER_CURRENT);

    // 连续采样正常后恢复，触发故障时的错误码保留到 State_Init。
    if (fault_limits_ok && encoder_recovered && encoder_errors == 0) {
        if (++fault_cnt >= 20000) {
            fault_cnt = 0;
            encoder_alarm_clear_cnt = 0;
            FocApp_DisableOutput();
            BspTimer_DisablePWM();
            foc_state.event = APP_EVENT_FAULT_CLEAR;
            return;
        }
    }else {
        fault_cnt = 0;
    }

    bool encoder_alarm = Foc.error_code == E_ENCODER_ERROR;
    if (encoder_disconnected && Foc.error_code == (E_ENCODER_ERROR | E_OVER_CURRENT) && fault_limits_ok) {
        // 保留过流故障记录，等电流稳定回落后再允许断线鸣叫。
        const uint16_t clear_cnt = (OVER_CURRENT_US + 49U) / 50U;
        if (encoder_alarm_clear_cnt < clear_cnt) encoder_alarm_clear_cnt++;
        encoder_alarm = encoder_alarm_clear_cnt >= clear_cnt;
    }else {
        encoder_alarm_clear_cnt = 0;
    }

    if (encoder_alarm && fault_limits_ok && Foc.flash_params.encoder_calib_valid == 1U &&
        flash_request.state != APP_FLASH_FAILED) {
        FocApp_BeepError();
    } else {
        FocApp_DisableOutput();
        BspTimer_DisablePWM();
    }

    foc_state.event = APP_EVENT_FAULT;
}

static StateFunc const stateFuncTable[APP_EVENT_COUNT][APP_STATE_COUNT] = {
    /* Current State:          RESET        INIT         READY        CALIB        ALIGN        RUN          FAULT */
    /* APP_EVENT_FAULT       */ {State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_FAULT_CLEAR */ {State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Init},
    /* APP_EVENT_RESET       */ {State_Reset, State_Reset, State_Reset, State_Reset, State_Reset, State_Reset, State_Fault},
    /* APP_EVENT_RESET_DONE  */ {State_Init,  State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_INIT        */ {State_Fault, State_Init,  State_Fault, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_INIT_DONE   */ {State_Fault, State_Ready, State_Fault, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_APP_OFF     */ {State_Fault, State_Fault, State_Ready, State_Init,  State_Init,  State_Init,  State_Fault},
    /* APP_EVENT_READY       */ {State_Fault, State_Fault, State_Ready, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_APP_ON      */ {State_Fault, State_Fault, State_Calib, State_Fault, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_CALIB       */ {State_Fault, State_Fault, State_Fault, State_Calib, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_CALIB_DONE  */ {State_Fault, State_Fault, State_Fault, State_Align, State_Fault, State_Fault, State_Fault},
    /* APP_EVENT_ALIGN       */ {State_Fault, State_Fault, State_Fault, State_Fault, State_Align, State_Fault, State_Fault},
    /* APP_EVENT_ALIGN_DONE  */ {State_Fault, State_Fault, State_Fault, State_Fault, State_Run,   State_Fault, State_Fault},
    /* APP_EVENT_RUN         */ {State_Fault, State_Fault, State_Fault, State_Fault, State_Fault, State_Run,   State_Fault},
    /* APP_EVENT_FLASH_ON    */ {State_Fault, State_Fault, State_Run,   State_Fault, State_Fault, State_Fault, State_Fault}
};

void Foc_StateMachineRuntime(void) {
    stateFuncTable[foc_state.event][foc_state.state]();
}
