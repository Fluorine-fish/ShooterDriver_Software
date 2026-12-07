/**
*   @file Foc.h
*   @brief
*   @author Wenxin HU
*   @date 2026/10/19
*   @version 1.0
*   @note
*/

#ifndef VESC_F4_FOC_H
#define VESC_F4_FOC_H

// #define ENCODER_NEED_CALIB

#define AUTO_KIRCHHOFF

#define UVLO 7.f
#define OVLO 30.f
#define OVER_TEMP 80.f
#define OVER_CURRENT 15.f
#define OVER_CURRENT_US 1000

#define CAN_TIMEOUT_MS 500

#define M2006_MOTOR_RS 0.2305f
#define M2006_MOTOR_LS 32.11e-6f
#define M2006_MOTOR_POLE_PAIRS 7.f
#define M2006_CURRENT_CONTROLLER_CROSS_FREQ 800.f // Hz
#define M2006_IQ_TARGET_RAMP_ACC_RATE 180.f         // A/s，限制力矩目标绝对值上升变化率
#define M2006_IQ_TARGET_RAMP_DEC_RATE 1800.f        // A/s，限制力矩目标绝对值下降变化率

#define M3508_MOTOR_RS 0.097f
#define M3508_MOTOR_LS 0.0485e-3f
#define M3508_MOTOR_POLE_PAIRS 7.f
#define M3508_CURRENT_CONTROLLER_CROSS_FREQ 450.f // Hz
#define M3508_IQ_TARGET_RAMP_ACC_RATE 150.f         // A/s，限制力矩目标绝对值上升变化率
#define M3508_IQ_TARGET_RAMP_DEC_RATE 1800.f        // A/s，限制力矩目标绝对值下降变化率

#define MOTOR_DT (1 / 20000.f)

#define SPEED_COMP_DELAY_US 0.f

#define MAX_MECH_RPM 12000.f                  // 机械转速上限
#define MAX_MECH_ACC_RPM_PER_S 15000.f        // 机械加速度上限

#endif //VESC_F4_FOC_H
