/**
*   @file FocAlg.h
*   @brief 
*   @author Wenxin HU
*   @date 2026/10/29
*   @version 1.0
*   @note
*/
#ifndef VESC_F4_FOCALG_H
#define VESC_F4_FOCALG_H

#include "FocMath.h"
#include "stdint.h"
#include "stdbool.h"
#include "Foc.h"

#define MIN_DUTY 0.02f
#define MAX_DUTY 0.98f
#define ALIGN_VOLTAGE 0.8f
#define ALIGN_CNT 5000
#define ENCODER_BLOCK_TEST_CNT 500
#define ENCODER_CALIB_CNT 2000
#define FLASH_MAGIC 0x48454E43u
#define FLASH_VERSION 4u

#define ENCODER_COMP_ANGLE (0.f)
#define ENCODER_DISCONNECT_RAWDATA_THRESHOLD 260
#define ENCODER_DISCONNECT_WINDOW_SIZE 16
#define ENCODER_DISCONNECT_LOW_RATIO_PERCENT 80
#define ENCODER_DISCONNECT_TIMEOUT_MS 200
#define ENCODER_DISCONNECT_RECOVERY_HIGH_CNT 12

#define OPENLOOP_CNT 500
#define HFI_VQ 1.5f

typedef struct {
    uint8_t length;
    bool is_full;

    float buffer[30];
    uint8_t cnt;
    float average;
}FocAlg_MovingAverageFilter_s;

typedef struct {
    float kp;
    float ki;
    float ka;
    float ts;
    float out_max;
    float error_sum_max;

    float error;
    float error_sum;

    float theta_e_hat;
    float omega_e_raw;
    float omega_e_hat;
    float last_theta_e_hat;
    float theta_e_delta;
    bool is_angle_initialized;

    FocAlg_MovingAverageFilter_s speed_filter;
}FocAlg_SinCosPll_s;

// 包含保存辨识+实时矫正的编码器
typedef enum {
    ENCODER_HALL_ERROR = 0b1,
    ENCODER_ADC_ERROR = 0b10,
    ENCODER_MOTOR_BLOCKED_ERROR = 0b100,
    ENCODER_CHOLESKY_ERROR = 0b1000,
    ENCODER_DET_A_ERROR = 0b10000,
    ENCODER_WRITE_FLASH_ERROR = 0b100000,
    ENCODER_DISCONNECT_ERROR = 0b1000000,
}FocAlg_EncoderError_e;

typedef struct {
    float m11;
    float m12;
    float m21;
    float m22;
    float o1;
    float o2;
}FocAlg_HallEncoder_Flash_s;

typedef struct {
    float start_omega_e;
    float full_comp_omega_e;
    float delay_time_us;

    bool is_comp_enable;
}FocAlg_HallEncoder_DelayComp_s;

typedef struct {
    uint32_t timeout_cnt;
    uint32_t disconnect_cnt[2];
    uint8_t low_data[2][ENCODER_DISCONNECT_WINDOW_SIZE];
    uint8_t low_cnt[2];
    uint8_t index;
    bool is_full;
}FocAlg_HallEncoder_DisconnectDaemon_s;

typedef struct {
    uint16_t calib_cnt;
    uint8_t fault_cnt;
    float matrix_P[3][2];
    float matrix_R[3][3];

    // 运行时数据
    float m11;
    float m12;
    float m21;
    float m22;
    float o1;
    float o2;

    float sin;
    float cos;
    float theta_e_hat;
    FocAlg_SinCosPll_s pll;
    FocAlg_HallEncoder_Flash_s flash;
    FocAlg_HallEncoder_DelayComp_s delay_comp;
    FocAlg_HallEncoder_DisconnectDaemon_s disconnect_daemon;

    uint8_t delta_cnt;
    uint8_t index;
    float last_theta_e;
    float delta_theta[20];
    float delta_sum;
    float omega_e_hat;

    uint8_t error_code;
    bool is_calibrated;
}FocAlg_HallEncoder_s;

typedef struct {
    float kp;
    float ki;
    float ka; // 建议Ka = 1/Kp
    float dt;
    float out_max;
    float error_sum_max;

    float target;
    float fdb;
    float error;

    float error_sum;
    float k_out;
    float i_out;
    float out;
    float delta_out;
}FocAlg_Pid_s;

typedef struct {
    float alpha;
    bool is_init;

    float out;
    float last_out;
}FocAlg_FirstOrderLowPassFilter_s;

typedef struct {
    float f0_hz;
    float fs_hz;
    float B_hz;
    float beta;
    float g;
    float theta_0;

    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
    float last_input[2];
    float last_output[2];
    float input;
    float output;

    bool is_params_error;
    bool is_init;
}FocAlg_NotchFilter_s;

typedef struct {
    float acc_slope;
    float dec_slope;
    float dt;

    float target;
    float out;
    float last_out;
}FocAlg_TargetRamper_s;

typedef struct {
    float rs;
    float ls;
    float ts;

    float u_alphabeta[2];
    float i_alphabeta[2];
    float last_i_alphabeta[2];

    float theta_e_hat;
}FocAlg_DirectEEMF_s;

typedef struct {
    float rs;
    float ls;
    float ts;
    float kp;
    float ki;
    float ka; // 建议Ka = 1/Kp
    float omega_filter_k; // 速度一阶低通滤波器参数
    float out_max;
    float error_sum_max;

    float error_sum;
    float u_alphabeta[2];
    float i_alphabeta[2];
    float last_i_alphabeta[2];
    float theta_e_raw;
    float out_delta;

    float omega_e_raw;
    float omega_m_raw; // m法测速
    float last_theta_e_hat;
    float p_out;
    float i_out;
    FocAlg_MovingAverageFilter_s speed_filter;

    float theta_e_hat;
    float omega_e_hat;
}FocAlg_PllEEMF_s;

typedef struct {
    float rs;
    float ls;
    float ts;
    float gain_h;
    float e_max;

    float inv_ld;
    float r_slash_ls;

    float u_alphabeta[2];
    float i_alphabeta[2];
    float i_alphabeta_hat[2];
    float voltage_alphabeta_hat[2];
    FocAlg_FirstOrderLowPassFilter_s theta_e_filter;

    float theta_e_hat_raw;
    float theta_e_hat;
}FocAlg_SmoEEMF_s;

typedef struct {
    // SMO
    float rs;
    float ls;
    float ts;
    float gain_h;
    float e_max;

    // PLL
    float kp;
    float ki;
    float ka; // 建议Ka = 1/Kp
    float out_max;
    float error_sum_max;
    float p_out;
    float i_out;
    float out_delta;

    float inv_ld;
    float r_slash_ls;

    float error_sum;
    float u_alphabeta[2];
    float i_alphabeta[2];
    float i_alphabeta_hat[2];
    float voltage_alphabeta_hat[2];
    FocAlg_MovingAverageFilter_s speed_filter;

    float theta_e_hat_raw;
    float theta_e_hat;
    float last_theta_e_hat;
    float omega_e_hat_raw;
    float omega_e_hat;
}FocAlg_PllSmoEEMF_s;

typedef enum {
    E_OVER_VOLTAGE = 0b1,
    E_UNDER_VOLTAGE = 0b10,
    E_OVER_CURRENT = 0b100,
    E_OVER_TEMPERATURE = 0b1000,
    E_OVER_VELOCITY = 0b10000,
    E_ENCODER_ERROR = 0b100000,
}Foc_Error_e;

typedef enum {
    MOTOR_UNKNOW = 0,
    MOTOR_M2006 = 1,
    MOTOR_M3508 = 2,
}Foc_MotorType_e;

typedef struct {
    float current;
    int16_t rpm;
}Foc_target_s;

typedef struct {
    Foc_MotorType_e motor_type;
    float rs;
    float ls;
    float pole_pairs;
    float current_controller_cross_freq;
    float iq_target_ramp_acc_rate;
    float iq_target_ramp_dec_rate;
}Foc_MotorData_s;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;

    uint32_t tx_id;
    uint32_t rx_id;
    Foc_MotorData_s motor_data;
    FocAlg_HallEncoder_Flash_s encoder_params;
    uint32_t encoder_calib_valid;

    uint32_t crc32;
}Foc_FlashParams_s;

typedef struct {
    float phase_current[3];
    float phase_current_kirchhoff[3];
    float phase_voltage[3];
    float vbus;
    float mos_temp;

    uint16_t align_cnt;

    Foc_MotorData_s motor_data;
    float dt;
    float theta_e;          // 电角度，rad
    float omega_e;          // 电角速度，rad/s
    float duty[3];
    float fdb_u_alphabeta[2]; // V
    float fdb_i_alphabeta[2]; // A
    float fdb_i_dq[2];        // A
    float fdb_i_alphabeta_kirchhoff[2]; // A
    float fdb_i_dq_kirchhoff[2];        // A
    float fdb_omega_e;        // 电角速度，rad/s
    float fdb_omega_m;        // 机械角速度，rad/s
    float fdb_rpm;            // 机械转速，RPM
    float fdb_erpm;           // 电转速，eRPM
    float fdb_theta_e;        // 观测电角度，rad
    float fdb_theta_m;        // 观测机械角度，rad
    float target_i_dq[2];     // A

    FocAlg_HallEncoder_s encoder;

    FocAlg_Pid_s id_controller;
    FocAlg_Pid_s iq_controller;
    FocAlg_Pid_s velocity_controller;
    FocAlg_TargetRamper_s iq_ramper;
    FocAlg_TargetRamper_s velocity_target_ramper;
    FocAlg_PllEEMF_s pll_eemf_observer;
    FocAlg_SmoEEMF_s smo_eemf_observer;
    FocAlg_PllSmoEEMF_s pll_smo_eemf_observer;
    FocAlg_FirstOrderLowPassFilter_s speed_lowpass_filter;
    FocAlg_FirstOrderLowPassFilter_s speed_filter;
    FocAlg_NotchFilter_s speed_notch_filter;

    bool is_velocity_controlled;
    uint16_t openloop_cnt;

    Foc_target_s cmd_target;
    Foc_FlashParams_s flash_params;
    uint8_t error_code; // 当前故障位，进入 FAULT 后保留到重新初始化

    float openloop_VF_target_voltage;
    float openloop_target_omega_e;
    float openloop_IF_target_id;
    float openloop_IF_target_iq;
    float closeloop_target_omega_e;
}Foc_s;

// Encoder
void FocAlg_HallEncoder_Init(FocAlg_HallEncoder_s* encoder,
    float kp, float ki, float ka, float ts, float out_max, float error_sum_max);
void FocAlg_HallEncoder_ResetFeedback(FocAlg_HallEncoder_s* encoder);
void FocAlg_HallEncoder_ApplyCalibration(Foc_s *foc);
void FocAlg_HallEncoder_DelayComp_Init(FocAlg_HallEncoder_DelayComp_s* comp,
    bool is_comp_enable, float start_speed_rpm, float full_comp_speed_rpm, float delay_time_us, float pole_pairs);
float FocAlg_HallEncoder_DelayComp_Calc(FocAlg_HallEncoder_DelayComp_s* comp, float theta_e, float omega_e);
void FocAlg_HallEncoder_DisconnectDaemon_Init(FocAlg_HallEncoder_DisconnectDaemon_s* daemon, uint16_t dt_us);
bool FocAlg_HallEncoder_DisconnectDaemon_Check(FocAlg_HallEncoder_s* encoder, uint16_t* input);
// 返回 true 时已生成可保存的校准记录。
bool FocAlg_HallEncoder_Calib(FocAlg_HallEncoder_s* encoder, uint16_t *input, float theta_ref);
void FocAlg_HallEncoder_Calc(FocAlg_HallEncoder_s* encoder, uint16_t *input);

// CRC
uint32_t FocAlg_Crc32_Calc(const void* data, uint32_t length);

// Hfi
float FocApp_Hfi_BootChime(uint8_t *finished, float dt);
float FocAlg_Hfi_AlarmChime(float dt);

// Foc
void FocAlg_DecoupleVoltageVector(float model, float theta, float* alphabeta);
void FocAlg_ClarkeTrans(float* input, float* output);
void FocAlg_ParkTrans(float theta_e, float* input, float* output);
void FocAlg_DqzTrans(float theta_e, float* input, float* output);
void FocAlg_InvParkTrans(float theta_e, float* input, float* output);
void FocAlg_InvClarkeTrans(float* input, float* output);
void FocAlg_DqVoltageVectorClamp(Foc_s *foc, float* input);
void FocAlg_DqCurrentCrossCouplingFeedforward(float omega_e, float ld, float lq,
    const float* i_dq, float* u_dq);

void FocAlg_VoltageCurrentConstructOpenLoop(Foc_s *foc);
void FocAlg_ZeroInjectSvpwm(Foc_s *foc, float* u_alphabeta);
void FocAlg_Spwm(Foc_s *foc, float* u_alphabeta);

// PID
void FocAlg_BackCalcPIController_Init(FocAlg_Pid_s *pid,
        float kp, float ki, float ka, float dt, float out_max, float i_max);
float FocAlg_BackCalcPIController_Calc(FocAlg_Pid_s *pid, float target, float fdb);
void FocAlg_BackCalaPIController_Clear(FocAlg_Pid_s *pid);
void FocAlg_TargetRamper_Init(FocAlg_TargetRamper_s* ramper, float acc_slope, float dec_slope, float dt, float initial_target);
float FocAlg_TargetRamper_Calc(FocAlg_TargetRamper_s* ramper, float target);
void FocAlg_TargetRamper_Clear(FocAlg_TargetRamper_s* ramper);

// PLL
void FocAlg_SinCosPll_Init(FocAlg_SinCosPll_s* pll,
    float kp, float ki, float ka, float ts, float out_max, float error_sum_max);
void FocAlg_SinCosPll_Calc(FocAlg_SinCosPll_s* pll, float sin, float cos);

// EEMF
void FocAlg_DirectEEMF_Init(FocAlg_DirectEEMF_s* eemf,
        float rs, float ls, float ts);
float FocAlg_DirectEEMF_Calc(FocAlg_DirectEEMF_s* eemf,
        float* u_alphabeta, float* i_alphabeta);
void FocAlg_PllEEMF_Init(FocAlg_PllEEMF_s* eemf,
    float rs, float ls, float ts, float kp, float ki, float ka, float out_max, float i_max, float omega_filter_k);
void FocAlg_PllEEMF_Calc(FocAlg_PllEEMF_s* eemf,
        float* u_alphabeta, float* i_alphabeta);
void FocAlg_SmoEEMF_Init(FocAlg_SmoEEMF_s* eemf,
        float rs, float ls, float ts, float gain_h, float e_max);
void FocAlg_SmoEEMF_Calc(FocAlg_SmoEEMF_s* eemf,
    float* u_alphabeta, float* i_alphabeta);
void FocAlg_PllSmoEEMF_Init(FocAlg_PllSmoEEMF_s* eemf,
    float rs, float ls, float ts, float gain_h, float e_max, float kp, float ki, float ka, float out_max, float i_max);
void FocAlg_PllSmoEEMF_Calc(FocAlg_PllSmoEEMF_s* eemf,
        float* u_alphabeta, float* i_alphabeta);

// Filter
void FocAlg_MovingAverageFilter_Init(FocAlg_MovingAverageFilter_s* filter, uint8_t length);
float FocAlg_MovingAverageFilter_Calc(FocAlg_MovingAverageFilter_s* filter, float input);
void FocAlg_FirstOrderLowPassFilter_Init(FocAlg_FirstOrderLowPassFilter_s* filter, float cut_off_freq, float ts);
float FocAlg_FirstOrderLowPassFilter_Calc(FocAlg_FirstOrderLowPassFilter_s* filter, float input);
float FocAlg_FirstOrderLowPassFilter_AngleCalc(FocAlg_FirstOrderLowPassFilter_s* filter, float input);
void FocAlg_NotchFilter_Init(FocAlg_NotchFilter_s* filter, float cut_off_freq_hz, float B_hz, float fs_hz);
float FocAlg_NotchFilter_Calc(FocAlg_NotchFilter_s* filter, float input);
float FocAlg_NotchFilter_UpdateFreqCalc(FocAlg_NotchFilter_s* filter, float input, float cut_off_freq_hz);

#endif //VESC_F4_FOCALG_H
