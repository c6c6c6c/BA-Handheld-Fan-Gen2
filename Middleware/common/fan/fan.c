/**
 ***********************************************************************************************************************
 * @file    fan.c
 * @brief   风扇控制模块，实现档位控制、PWM 启动渐变、转速反馈及休眠等待管理
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-12
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "fan.h"
#include "bsp_tim1.h"


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 风扇控制模块运行状态
 * @note  保存当前运行模式、PWM 渐变状态、转速反馈计数、
 *        休眠等待计数及反馈检测超时状态。
 */
fan_t fan;


/* Constants ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 风扇各运行模式对应的 PWM 目标值
 * @note  数组索引直接对应 fan_mode_enum_t 的枚举数值。
 *
 *        FAN_MODE_0 = 0：PWM    0，风扇关闭；
 *        FAN_MODE_5 = 1：PWM  999，对应最高运行档位；
 *        FAN_MODE_4 = 2：PWM  955；
 *        FAN_MODE_3 = 3：PWM  909；
 *        FAN_MODE_2 = 4：PWM  864；
 *        FAN_MODE_1 = 5：PWM  818，对应最低运行档位。
 *
 *        PWM 数值为底层定时器比较值，
 *        实际占空比取决于 TIM1 的 ARR 和 PWM 输出极性。
 */
uint16_t TABLE_FAN_PWM_DUTY_NORMAL[FAN_MODE_TYPE_NUM] =
{
    0, 999, 955, 909, 864, 818,
};


/* Callback functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_tim1_ch4_inputCapture_Callback
//  Description: 处理 TIM1 CH4 风扇转速反馈输入捕获
//  Param      : None
//  Return     : None
//  Others     : 获取定时器累计计数及当前捕获值；
//               根据相邻捕获值计算反馈脉冲周期；
//               对计数器回绕情况进行周期补偿；
//               检测到反馈脉冲后清除转速超时计数；
//               捕获周期低于最小阈值时将转速标记为 UINT32_MAX；
//               有效捕获周期通过 COUNT_TO_SPEED() 转换为 RPM
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void bsp_tim1_ch4_inputCapture_Callback(void)
{
    /* 获取 TIM1 累计计数值及 CH4 当前捕获值。 */
    fan.pulseVal  = bsp_tim1_Count();
    fan.nowCapVal = bsp_tim1_ch4_inputCapture_Count();

    /*
     * 根据定时器累计计数状态计算反馈脉冲周期。
     *
     * 累计计数非零时，使用累计值补偿捕获计数差；
     * 否则直接计算相邻两次捕获的差值。
     */
    if (fan.pulseVal != 0U)
    {
        fan.pulseVal -= fan.lastCapVal;
        fan.pulseVal += fan.nowCapVal;
    }
    else
    {
        /* 当前捕获值大于上一次捕获值，直接计算差值。 */
        if (fan.nowCapVal > fan.lastCapVal)
        {
            fan.pulseVal = fan.nowCapVal - fan.lastCapVal;
        }
        else
        {
            /* 捕获计数发生回绕时补偿一个计数周期。 */
            fan.pulseVal = fan.nowCapVal + (TIM1_SYS_TIMER_FRE - fan.lastCapVal);
        }
    }

    /* 保存当前捕获值，供下一次反馈周期计算使用。 */
    fan.lastCapVal = fan.nowCapVal;

    /* 收到反馈脉冲后重新开始转速反馈超时计数。 */
    fan.timeout = 0U;

    /* 排除周期过短的异常捕获数据。 */
    if (fan.pulseVal < FAN_FEEDBACK_CAPTURE_VALUE_MIN)
    {
        fan.speed = UINT32_MAX;
    }
    else
    {
        /* 将有效脉冲周期转换为风扇转速。 */
        fan.speed = COUNT_TO_SPEED(fan.pulseVal);
    }
}


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : fan_pwm_ramp_rst
//  Description: 复位风扇 PWM 启动及渐变控制状态
//  Param      : None
//  Return     : None
//  Others     : 清除当前 PWM、目标 PWM 及 S 曲线运行参数；
//               停止当前 S 曲线渐变过程；
//               清除线性 PWM 渐变计时；
//               将启动阶段计数设置为 FAN_LAUNCH_TIME；
//               本函数不直接操作 PWM 寄存器或风扇供电通路
//  Author     : Chen Liang 2026-10-23
*******************************************************************************/
void fan_pwm_ramp_rst(void)
{
    /* 清除实际 PWM 和目标 PWM。 */
    fan.ramp.realPwm         = 0U;
    fan.ramp.tagrtPwm        = 0U;

    /* 清除 S 曲线渐变控制状态。 */
    fan.ramp.curveStartPwm   = 0U;
    fan.ramp.curveTargetPwm  = 0U;
    fan.ramp.curveElapsedMs  = 0U;
    fan.ramp.curveDurationMs = 0U;
    fan.ramp.curveActive     = false;

    /* 清除线性渐变计时，重新设置启动阶段计数。 */
    fan.ramp.times           = 0U;
    fan.ramp.start_times     = FAN_LAUNCH_TIME;
}


/*******************************************************************************
//  Function   : fan_pwm_ramp_ctrl
//  Description: 根据目标 PWM 执行启动控制及线性平滑调速
//  Param      : tagrtPwm - 目标 PWM 输出比较值
//  Return     : None
//  Others     : 启动阶段将 PWM 设置为 FAN_LAUNCH_PWM；
//               启动计数结束后将 PWM 设置为 FAN_START_PWM；
//               正常运行时按照 FAN_RAMP_STEP_TIME 累计调速周期；
//               每次根据目标方向增减 FAN_RAMP_STEP；
//               当剩余差值小于单次步进时直接设置为目标值；
//               目标 PWM 可在运行过程中动态更新
//  Author     : Chen Liang 2026-10-23
*******************************************************************************/
static void fan_pwm_ramp_ctrl(uint16_t tagrtPwm)
{
    /* 保存当前目标 PWM，供外部模块读取渐变状态。 */
    fan.ramp.tagrtPwm = tagrtPwm;

    /*
     * 风扇启动阶段。
     *
     * 在 start_times 非零期间输出启动 PWM；
     * 启动计数结束后切换至初始调速 PWM。
     */
    if (fan.ramp.start_times > 0)
    {
        /* 启动阶段输出固定 PWM。 */
        fan.ramp.realPwm = FAN_LAUNCH_PWM;

        /* 递减启动阶段计数。 */
        fan.ramp.start_times--;

        /* 启动阶段结束后进入正常渐变阶段。 */
        if (fan.ramp.start_times == 0)
        {
            fan.ramp.realPwm = FAN_START_PWM;
            fan.ramp.times   = 0U;
        }
    }
    else
    {
        /* 累计线性 PWM 渐变控制周期。 */
        fan.ramp.times++;

        /*
         * 渐变计数超过调整间隔，
         * 且当前 PWM 尚未到达目标值时执行一次调整。
         */
        if ((fan.ramp.times > FAN_RAMP_STEP_TIME) && (fan.ramp.realPwm != tagrtPwm))
        {
            /* 重置 PWM 渐变计数。 */
            fan.ramp.times = 0U;

            /*
             * 当前 PWM 与目标 PWM 的差值小于单次步进时，
             * 直接设置目标值，避免调节越界或反复振荡。
             */
            if ((fan.ramp.realPwm > tagrtPwm && (fan.ramp.realPwm - tagrtPwm) < FAN_RAMP_STEP)
            ||  (fan.ramp.realPwm < tagrtPwm && (tagrtPwm - fan.ramp.realPwm) < FAN_RAMP_STEP))
            {
                fan.ramp.realPwm = tagrtPwm;
                return;
            }

            /* 根据目标 PWM 与实际 PWM 的大小关系执行加减速。 */
            fan.ramp.realPwm += tagrtPwm > fan.ramp.realPwm ? FAN_RAMP_STEP : -FAN_RAMP_STEP;
        }
    }
}


/*
 * 以下 S 曲线调速算法为保留代码，当前未启用。
 *
 * 使用 smoothstep 函数：
 *
 *     y = 3x² - 2x³
 *
 * 通过整数定点运算实现平滑调速。
 * 可在后续需要双向 S 曲线时恢复使用。
 */

/*******************************************************************************
//  Function   : fan_pwm_s_curve_ctrl
//  Description: 使用 S 曲线实现风扇 PWM 平滑加减速
//  Param      : targetPwm - 目标 PWM 输出比较值
//  Return     : None
//  Others     : 使用 smoothstep 曲线计算 PWM 插值；
//               采用整数定点运算，避免浮点数学库依赖；
//               目标 PWM 发生变化时重新规划渐变曲线；
//               根据 PWM 差值计算渐变时间并执行上下限约束；
//               当前函数已注释，未参与实际风扇控制
//  Author     : Chen Liang 2026-12-03
*******************************************************************************/
//static void fan_pwm_s_curve_ctrl(uint16_t targetPwm)
//{
//    uint32_t deltaPwm;
//    uint32_t normalizedTime;
//    uint32_t smoothFactor;
//
//    /* 同步目标 PWM，供外部检测渐变是否完成。 */
//    fan.ramp.tagrtPwm = targetPwm;
//
//    /* 当前 PWM 已达到目标值时结束 S 曲线。 */
//    if (targetPwm == fan.ramp.realPwm)
//    {
//        fan.ramp.curveActive = false;
//        return;
//    }
//
//    /* 首次进入或目标改变时重新建立 S 曲线。 */
//    if ((!fan.ramp.curveActive) ||
//        (fan.ramp.curveTargetPwm != targetPwm))
//    {
//        fan.ramp.curveStartPwm  = fan.ramp.realPwm;
//        fan.ramp.curveTargetPwm = targetPwm;
//        fan.ramp.curveElapsedMs = 0U;
//        fan.ramp.curveActive    = true;
//
//        /* 计算当前 PWM 与目标 PWM 的绝对差值。 */
//        if (targetPwm > fan.ramp.curveStartPwm)
//        {
//            deltaPwm = (uint32_t)targetPwm -
//                       (uint32_t)fan.ramp.curveStartPwm;
//        }
//        else
//        {
//            deltaPwm = (uint32_t)fan.ramp.curveStartPwm -
//                       (uint32_t)targetPwm;
//        }
//
//        /* 根据 PWM 差值估算本次 S 曲线运行时间。 */
//        fan.ramp.curveDurationMs =
//            (deltaPwm * (FAN_RAMP_STEP_TIME + 1U) +
//             FAN_RAMP_STEP - 1U) / FAN_RAMP_STEP;
//
//        /* 限制 S 曲线最短和最长时间。 */
//        if (fan.ramp.curveDurationMs < FAN_S_CURVE_TIME_MIN)
//        {
//            fan.ramp.curveDurationMs = FAN_S_CURVE_TIME_MIN;
//        }
//        else if (fan.ramp.curveDurationMs > FAN_S_CURVE_TIME_MAX)
//        {
//            fan.ramp.curveDurationMs = FAN_S_CURVE_TIME_MAX;
//        }
//    }
//
//    /* 每次周期调用推进 1ms 的曲线时间。 */
//    if (fan.ramp.curveElapsedMs < fan.ramp.curveDurationMs)
//    {
//        fan.ramp.curveElapsedMs++;
//    }
//
//    /* 曲线运行完成后直接设置目标 PWM。 */
//    if (fan.ramp.curveElapsedMs >= fan.ramp.curveDurationMs)
//    {
//        fan.ramp.realPwm     = targetPwm;
//        fan.ramp.curveActive = false;
//        return;
//    }
//
//    /* 将当前曲线时间归一化至 0～1000。 */
//    normalizedTime =
//        (fan.ramp.curveElapsedMs * FAN_S_CURVE_SCALE) /
//        fan.ramp.curveDurationMs;
//
//    /* smoothstep：y = x²(3 - 2x)。 */
//    smoothFactor =
//        (uint32_t)(((uint64_t)normalizedTime *
//                    (uint64_t)normalizedTime *
//                    (3U * FAN_S_CURVE_SCALE - 2U * normalizedTime)) /
//                   ((uint64_t)FAN_S_CURVE_SCALE *
//                    (uint64_t)FAN_S_CURVE_SCALE));
//
//    /* 根据调速方向计算对应的 PWM 插值。 */
//    if (fan.ramp.curveTargetPwm > fan.ramp.curveStartPwm)
//    {
//        deltaPwm = (uint32_t)fan.ramp.curveTargetPwm -
//                   (uint32_t)fan.ramp.curveStartPwm;
//
//        fan.ramp.realPwm = (uint16_t)(
//            (uint32_t)fan.ramp.curveStartPwm +
//            (deltaPwm * smoothFactor + FAN_S_CURVE_SCALE / 2U) /
//            FAN_S_CURVE_SCALE);
//    }
//    else
//    {
//        deltaPwm = (uint32_t)fan.ramp.curveStartPwm -
//                   (uint32_t)fan.ramp.curveTargetPwm;
//
//        fan.ramp.realPwm = (uint16_t)(
//            (uint32_t)fan.ramp.curveStartPwm -
//            (deltaPwm * smoothFactor + FAN_S_CURVE_SCALE / 2U) /
//            FAN_S_CURVE_SCALE);
//    }
//}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : fan_Init
//  Description: 初始化风扇控制模块
//  Param      : None
//  Return     : None
//  Others     : 将风扇模式设置为关闭状态；
//               清除反馈转速并设置休眠等待计数；
//               复位 PWM 启动及渐变状态；
//               将硬件 PWM 输出设置为 0；
//               关闭风扇主接地通路；
//               应在相关 GPIO 和 TIM1 初始化完成后调用
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_Init(void)
{
    /* 初始化风扇运行模式及转速状态。 */
    fan.mode       = FAN_MODE_0;
    fan.speed      = 0U;
    fan.sleep_wait = FAN_SLEEP_WAIT_TIME;

    /* 复位风扇启动及 PWM 渐变状态。 */
    fan_pwm_ramp_rst();

    /* 清除硬件 PWM 输出。 */
    bsp_tim1_ch1_pwm_setduty(0U);

    /* 关闭风扇主接地通路。 */
    FAN_CTRL_CLOSE();
}


/*******************************************************************************
//  Function   : fan_sleep_wait
//  Description: 重新设置风扇休眠唤醒等待计数
//  Param      : None
//  Return     : None
//  Others     : 将 sleep_wait 恢复为 FAN_SLEEP_WAIT_TIME；
//               后续由 fan_1ms_task() 每周期递减；
//               等待计数非零期间保持风扇 PWM 关闭；
//               本函数不直接控制 GPIO 或定时器寄存器
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_sleep_wait(void)
{
    /* 重新开始风扇休眠唤醒等待。 */
    fan.sleep_wait = FAN_SLEEP_WAIT_TIME;
}


/*******************************************************************************
//  Function   : fan_1ms_task
//  Description: 执行风扇 1ms 周期控制任务
//  Param      : None
//  Return     : None
//  Others     : 检测转速反馈超时并更新转速状态；
//               检查当前风扇模式是否处于有效范围；
//               更新风扇休眠唤醒等待计数；
//               停机或等待期间关闭 PWM 和风扇主供电通路；
//               运行时先开启主供电通路，再执行 PWM 渐变控制；
//               当前采用线性 PWM 渐变，不使用 S 曲线
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_1ms_task(void)
{
    /* 检测风扇转速反馈超时。 */
    if (fan.timeout < FAN_FEEDBACK_DETECT_TIME)
    {
        fan.timeout++;
    }
    else
    {
        /* 超过反馈检测时间仍未收到脉冲时将转速置零。 */
        fan.speed = 0U;
    }

    /* 风扇模式超出有效范围时强制恢复为关闭模式。 */
    if (fan.mode >= FAN_MODE_TYPE_NUM)
    {
        fan.mode = FAN_MODE_0;
    }

    /* 递减风扇休眠唤醒等待计数。 */
    if (fan.sleep_wait){fan.sleep_wait--;}

    /*
     * 当前模式为关闭，或休眠等待尚未完成时，
     * 保持风扇主供电通路及 PWM 输出关闭。
     */
    if (fan.mode == FAN_MODE_0 || fan.sleep_wait)
    {
        /* 先关闭硬件 PWM 输出。 */
        bsp_tim1_ch1_pwm_setduty(0U);

        /* 复位启动及 PWM 渐变状态。 */
        fan_pwm_ramp_rst();

        /* 关闭风扇主接地通路。 */
        FAN_CTRL_CLOSE();
    }
    else
    {
        /* 先接通风扇主接地通路。 */
        FAN_CTRL_OPEN();

        /* 根据当前风扇模式获取目标 PWM 并执行线性渐变。 */
        fan_pwm_ramp_ctrl(TABLE_FAN_PWM_DUTY_NORMAL[fan.mode]);

        /* 将实际 PWM 值写入 TIM1 输出通道。 */
        bsp_tim1_ch1_pwm_setduty(fan.ramp.realPwm);
    }
}


/*******************************************************************************
//  Function   : fan_set_speedmode
//  Description: 设置风扇目标运行模式
//  Param      : mode - 目标风扇运行模式枚举值
//  Return     : None
//  Others     : 将传入模式保存至风扇运行状态；
//               当前函数不直接修改 PWM 输出；
//               模式有效性由 fan_1ms_task() 统一检查
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_set_speedmode(uint8_t mode)
{
    /* 更新当前目标运行模式。 */
    fan.mode = (fan_mode_enum_t)mode;
}


/*******************************************************************************
//  Function   : fan_get_speedmode
//  Description: 获取当前风扇运行模式
//  Param      : None
//  Return     : 当前风扇运行模式，类型 fan_mode_enum_t
//  Others     : 返回当前内部模式枚举值；
//               可用于应用层逻辑和显示管理
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
fan_mode_enum_t fan_get_speedmode(void)
{
    return fan.mode;
}


/*******************************************************************************
//  Function   : fan_get_speed
//  Description: 获取当前风扇反馈转速
//  Param      : None
//  Return     : 当前风扇转速，正常情况下单位 RPM
//  Others     : 转速由 TIM1 CH4 输入捕获脉冲周期换算；
//               反馈超时后返回 0；
//               捕获脉冲周期异常过小时可能返回 UINT32_MAX
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
uint32_t fan_get_speed(void)
{
    return fan.speed;
}


/*******************************************************************************
//  Function   : fan_set_timeoutFlg
//  Description: 设置风扇转速反馈超时标志
//  Param      : None
//  Return     : None
//  Others     : 仅设置 timeoutFlg 为 true；
//               不修改实际转速、PWM 或运行模式
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_set_timeoutFlg(void)
{
    fan.timeoutFlg = true;
}


/*******************************************************************************
//  Function   : fan_clean_timeoutFlg
//  Description: 清除风扇转速反馈超时标志
//  Param      : None
//  Return     : None
//  Others     : 仅将 timeoutFlg 设置为 false；
//               不直接修改转速、PWM 或运行模式
//  Author     : Chen Liang 2026-10-12
*******************************************************************************/
void fan_clean_timeoutFlg(void)
{
    fan.timeoutFlg = false;
}
