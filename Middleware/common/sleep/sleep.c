
/**
 ***********************************************************************************************************************
 * @file    sleep.c
 * @brief   系统低功耗管理，实现休眠条件检测、唤醒来源识别、时钟切换及外设恢复
 * @author  Su Jiawei
 * @version 1.0.0
 * @date    2025-09-03
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_system.h"
#include "app_bms.h"

#include "bsp_adc.h"
#include "bsp_gpio.h"
#include "bsp_exti.h"
#include "bsp_uart1.h"
#include "bsp_pga2.h"
#include "bsp_tim1.h"
#include "bsp_tim16.h"
#include "bsp_tim3.h"
#include "bsp_rcc.h"
#include "bsp_wdg.h"
#include "bsp_lptim.h"


#include "fan_protocol.h"
#include "bms_convert.h"
#include "timer_base.h"
#include "aip650e.h"
#include "button.h"
#include "sleep.h"
#include "bms.h"
#include "fan.h"

/* Macro -------------------------------------------------------------------------------------------------------------*/


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 系统休眠管理状态
 * @note  保存休眠条件计数、休眠触发标志、唤醒来源和休眠锁定状态。
 *
 *        flg        : 休眠触发原因；
 *        rouse      : 外部中断记录的唤醒来源；
 *        lock_sleep : 低功耗循环保持标志。
 *
 *        lock_sleep 为 true 时继续休眠循环，
 *        为 false 时请求退出休眠并恢复系统运行。
 */
sleep_t sleep_ctrl = {0};


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_power_off_handle
//  Description: 检测电源按键释放及 USB 断开触发的休眠条件
//  Param      : None
//  Return     : None
//  Others     : 电源按键未按下、USB 未插入且 SOC 初始化完成时累计计数；
//               超过 SYSTEM_SLEEP_POWER_OFF_DELAY_TIME 后置位休眠标志；
//               条件不满足或休眠标志已置位时清除等待计数；
//               按 1ms 周期调用时，计数值对应约定的毫秒时间
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_power_off_handle(void)
{
    /* 判断电源按键是否释放、USB 是否断开以及 SOC 是否初始化。 */
    bool state = (botton_getCurrState(BUTTON_ITEM_POWER) != BUTTON_PRESS)
              && (System.logic.usb_present == 0U)
              && bms_battery.soc_Init;

    /* 满足条件且尚未触发休眠时累计等待时间。 */
    if (state && !sleep_ctrl.flg.bit.power_off_flg)
    {
        sleep_ctrl.power_off_count++;

        /* 等待时间超过阈值后触发电源关闭休眠请求。 */
        if (sleep_ctrl.power_off_count > SYSTEM_SLEEP_POWER_OFF_DELAY_TIME)
        {
            sleep_ctrl.power_off_count       = 0;
            sleep_ctrl.flg.bit.power_off_flg = true;
        }
    }
    else
    {
        /* 条件不满足或休眠标志已置位时清除计数。 */
        sleep_ctrl.power_off_count = 0U;
    }
}


/*******************************************************************************
//  Function   : sleep_low_battery_handle
//  Description: 检测电池低电量触发的休眠条件
//  Param      : None
//  Return     : None
//  Others     : SOC 低于 0.5%、USB 未插入且 SOC 初始化完成时累计计数；
//               超过 SYSTEM_SLEEP_LOW_BATTERY_DELAY_TIME 后触发休眠；
//               低电量休眠标志用于通知应用层保存 BMS 数据；
//               条件不满足或标志已置位时清除等待计数
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_low_battery_handle(void)
{
    /* 判断当前电池电量、USB 输入及 SOC 初始化状态。 */
    bool state = (bms_battery.soc_info.soc < APP_LOGIC_CLOSE_LOADER_SOC)
              && (System.logic.usb_present == 0U)
              && bms_battery.soc_Init;

    /* 满足低电量休眠条件且尚未触发休眠。 */
    if (state && !sleep_ctrl.flg.bit.low_battery_flg)
    {
        sleep_ctrl.low_battery_count++;

        /* 低电量条件持续超过延时阈值后触发休眠。 */
        if (sleep_ctrl.low_battery_count > SYSTEM_SLEEP_LOW_BATTERY_DELAY_TIME)
        {
            sleep_ctrl.low_battery_count       = 0;
            sleep_ctrl.flg.bit.low_battery_flg = true;
        }
    }
    else
    {
        /* 条件不满足或标志已置位时清除计数。 */
        sleep_ctrl.low_battery_count = 0U;
    }
}


/*******************************************************************************
//  Function   : sleep_non_loader_handle
//  Description: 检测设备开机但风扇及雾化均关闭时的休眠条件
//  Param      : None
//  Return     : None
//  Others     : 系统处于开机状态且 SOC 不低于 0.5%；
//               风扇和雾化均关闭，两个功能按键均未按下；
//               USB 未插入、未请求显示 SOC 且 SOC 已初始化；
//               条件持续超过 SYSTEM_SLEEP_NON_LOADER_DELAY_TIME
//               后置位 non_loader_flg；
//               条件不满足或标志已置位时清除等待计数
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_non_loader_handle(void)
{
    /* 检测设备开机无负载及相关按键、显示状态。 */
    bool state =
         0                                                       &&
        (System.logic.power == 1U)                               &&
        (bms_battery.soc_info.soc >= APP_LOGIC_CLOSE_LOADER_SOC) &&
        (System.logic.fan_mode  == FAN_MODE_0)                   &&
        (System.logic.mist_mode == MIST_MODE_CLOSE)              &&
        (botton_getCurrState(BUTTON_ITEM_FAN)  != BUTTON_PRESS)  &&
        (botton_getCurrState(BUTTON_ITEM_MIST) != BUTTON_PRESS)  &&
        (System.logic.usb_present == 0U)                         &&
        (bms_battery.soc_Init);

    /* 满足开机无负载休眠条件且尚未触发休眠。 */
    if (state && !sleep_ctrl.flg.bit.non_loader_flg)
    {
        sleep_ctrl.non_loader_count++;

        /* 等待时间超过设定阈值后触发无负载休眠。 */
        if (sleep_ctrl.non_loader_count > SYSTEM_SLEEP_NON_LOADER_DELAY_TIME)
        {
            sleep_ctrl.non_loader_count       = 0;
            sleep_ctrl.flg.bit.non_loader_flg = true;
        }
    }
    else
    {
        /* 条件失效或标志已置位时清除等待计数。 */
        sleep_ctrl.non_loader_count = 0U;
    }
}


/* Interrupt callbacks ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_exti_usb_Callback
//  Description: USB 输入外部中断唤醒回调
//  Param      : None
//  Return     : None
//  Others     : USB_IN 产生有效外部中断时调用；
//               清除休眠锁定标志并记录 USB 唤醒来源；
//               具体唤醒有效性由 sleep_rouse_rule() 进一步判断；
//               外设恢复由休眠管理流程统一处理
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_usb_Callback(void)
{
    /* 请求退出休眠循环，并记录 USB 输入唤醒事件。 */
    sleep_ctrl.lock_sleep       = 0;
    sleep_ctrl.rouse.bit.usb_in = 1;
}


/*******************************************************************************
//  Function   : bsp_exti_mist_botton_Callback
//  Description: 雾化按键外部中断唤醒回调
//  Param      : None
//  Return     : None
//  Others     : MIST_SW 产生有效外部中断时调用；
//               清除休眠锁定标志并记录雾化按键唤醒来源；
//               是否允许唤醒由后续唤醒规则判断；
//               建议保持回调处理简短
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_mist_botton_Callback(void)
{
    /* 请求退出休眠循环，并记录雾化按键唤醒事件。 */
    sleep_ctrl.lock_sleep         = 0;
    sleep_ctrl.rouse.bit.mist_btn = 1;
}


/*******************************************************************************
//  Function   : bsp_exti_fan_botton_Callback
//  Description: 风扇按键外部中断唤醒回调
//  Param      : None
//  Return     : None
//  Others     : FAN_SW 产生有效外部中断时调用；
//               清除休眠锁定标志并记录风扇按键唤醒来源；
//               是否允许唤醒由后续唤醒规则判断；
//               具体风扇按键事件由应用层处理
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_fan_botton_Callback(void)
{
    /* 请求退出休眠循环，并记录风扇按键唤醒事件。 */
    sleep_ctrl.lock_sleep        = 0;
    sleep_ctrl.rouse.bit.fan_btn = 1;
}


/*******************************************************************************
//  Function   : bsp_exti_power_Callback
//  Description: 电源按键外部中断唤醒回调
//  Param      : None
//  Return     : None
//  Others     : POWER_SW 产生有效外部中断时调用；
//               清除休眠锁定标志并记录电源按键唤醒来源；
//               电源按键稳定性由 sleep_rouse_rule() 判断；
//               实际开关机状态由应用层电源逻辑处理
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_power_Callback(void)
{
    /* 请求退出休眠循环，并记录电源按键唤醒事件。 */
    sleep_ctrl.lock_sleep      = 0;
    sleep_ctrl.rouse.bit.power = 1;
}


/* Wake-up control ---------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_rouse_rule
//  Description: 根据电池状态及外部唤醒来源判断是否退出低功耗
//  Param      : None
//  Return     : None
//  Others     : 休眠锁定仍有效时直接返回；
//               SOC 低于 0.5% 或电源按键当前为高电平时，
//               限制仅由风扇或雾化按键产生的唤醒；
//               对允许处理的唤醒来源进行连续电平保持检测；
//               保持条件满足超过 2000 次轮询后确认唤醒；
//               电源按键有效且 SOC 不低于 0.5% 时请求显示 SOC；
//               风扇或雾化按键有效时设置快速显示标志；
//               按键提前释放或输入条件失效时重新锁定休眠
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_rouse_rule(void)
{
    uint32_t Cnt = 0;

    /* 当前没有收到退出休眠请求时直接返回。 */
    if (sleep_ctrl.lock_sleep)
    {
        return;
    }

    /*
     * 判断是否需要限制风扇及雾化按键唤醒。
     *
     * 1. 电池 SOC 低于 0.5%；
     * 2. 电源按键引脚当前处于高电平。
     *
     * 当前代码中的限制逻辑仅针对单独的功能按键唤醒。
     */
    if (bms_battery.soc_info.soc < 0.5 || (LL_GPIO_ReadInputPort(POWER_SW_PORT) & POWER_SW_PIN) != 0)
    {
        /*
         * 电源按键或 USB 输入已记录唤醒事件时，
         * 保持当前休眠锁定状态不变。
         */
        if (sleep_ctrl.rouse.bit.power || sleep_ctrl.rouse.bit.usb_in)
        {
        }
        /*
         * 仅由风扇或雾化按键唤醒时，
         * 重新设置休眠锁定并清除对应唤醒来源。
         */
        else if (sleep_ctrl.rouse.bit.fan_btn || sleep_ctrl.rouse.bit.mist_btn)
        {
            sleep_ctrl.lock_sleep         = 1;
            sleep_ctrl.rouse.bit.fan_btn  = 0;
            sleep_ctrl.rouse.bit.mist_btn = 0;
        }
    }

    /*
     * 唤醒仍被允许时，开始检测输入电平是否持续有效。
     * 使用循环轮询方式对本次唤醒进行保持确认。
     */
    if (sleep_ctrl.lock_sleep == 0)
    {
        while (1)
        {
            __nop();

            /*
             * 根据本次记录的唤醒来源检查对应 GPIO 电平。
             *
             * POWER_SW：记录电源键事件且引脚为低电平；
             * USB_IN  ：记录 USB 输入事件且引脚为高电平；
             * FAN_SW  ：记录风扇键事件且引脚为低电平；
             * MIST_SW ：记录雾化键事件且引脚为低电平。
             *
             * 任意已记录来源持续满足对应条件时累计计数。
             */
            if ((sleep_ctrl.rouse.bit.power    && (LL_GPIO_ReadInputPort(POWER_SW_PORT)   & POWER_SW_PIN) == 0)
            ||  (sleep_ctrl.rouse.bit.usb_in   && (LL_GPIO_ReadInputPort(BMS_USB_IN_PORT) & BMS_USB_IN_PIN))
            ||  (sleep_ctrl.rouse.bit.fan_btn  && (LL_GPIO_ReadInputPort(FAN_SW_PORT)     & FAN_SW_PIN)   == 0)
            ||  (sleep_ctrl.rouse.bit.mist_btn && (LL_GPIO_ReadInputPort(MIST_SW_PORT)    & MIST_SW_PIN)  == 0))
            {
                /* 输入保持有效时累计循环次数。 */
                Cnt++;

                /* 连续满足条件超过 2000 次后确认唤醒。 */
                if (Cnt > 2000) /* 原代码估计约 8ms，实际时间需实测 */
                {
                    /*
                     * 电源按键唤醒：
                     * SOC 不低于 0.5% 时请求显示电池电量，
                     * 同时清除低电量负载限制更新标志。
                     */
                    if (sleep_ctrl.rouse.bit.power)
                    {
                        if (bms_battery.soc_info.soc >= 0.5)
                        {
                            System.logic.limit_update    = false;
                        }
                    }
                    /*
                     * 风扇或雾化按键唤醒：
                     * 设置快速显示控制参数。
                     */
                    else if (sleep_ctrl.rouse.bit.fan_btn || sleep_ctrl.rouse.bit.mist_btn)
                    {
                        System.logic.sleep_fast_display = 3;
                    }

                    /* 本次唤醒保持检测通过。 */
                    break;
                }
            }
            else
            {
                /*
                 * 输入电平提前失效，
                 * 认为本次唤醒保持条件不满足。
                 */
                sleep_ctrl.lock_sleep = 1;
                break;
            }
        }
    }
}


/* Clock and low-power control ---------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : enter_sleep
//  Description: 执行一次深度低功耗等待
//  Param      : None
//  Return     : None
//  Others     : 将电压调节器配置为 DLPR 模式；
//               设置 SLEEPDEEP 位；
//               使用 WFI 指令等待允许唤醒的中断请求；
//               从 WFI 返回后清除深度休眠选择；
//               不负责 PLL、系统时基及外设恢复
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void enter_sleep(void)
{
    /* 将稳压器配置为 DLPR 低功耗模式。 */
    LL_PWR_SetVoltageRegulatorMode(LL_PWR_VOLTAGE_REGULATOR_MODE_DLPR);

    /* 使能深度休眠选择。 */
    LL_LPM_EnableDeepSleep();

    /* 等待允许唤醒的中断事件。 */
    __WFI();

    /* 唤醒返回后清除深度休眠选择。 */
    LL_LPM_EnableSleep();
}


/*******************************************************************************
//  Function   : init_systemclock_pll_off
//  Description: 将系统时钟切换至 8MHz HSI 并关闭 PLL
//  Param      : None
//  Return     : None
//  Others     : 使能并配置 8MHz HSI；
//               等待 HSI 就绪后切换系统时钟源；
//               关闭 PLL 并设置 AHB/APB1 不分频；
//               更新 8MHz 对应的系统时钟及毫秒时基
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void init_systemclock_pll_off(void)
{
    /* 使能 HSI，并配置为 8MHz。 */
    LL_RCC_HSI_Enable();
    LL_RCC_HSI_SetCalibFreq(LL_RCC_HSICALIBRATION_8MHz);

    /* 等待 HSI 时钟稳定。 */
    while (LL_RCC_HSI_IsReady() != 1)
    {
    }

    /* 设置 AHB 时钟不分频。 */
    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);

    /* 将系统时钟切换至 HSISYS。 */
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_HSISYS);

    /* 等待系统时钟切换完成。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_HSISYS)
    {
    }

    /* 关闭 PLL。 */
    RCC->CR &= ~(1 << 24);

    /* 设置 APB1 时钟不分频。 */
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_1);

    /* 更新 8MHz 对应的系统时钟及毫秒时基。 */
    LL_Init1msTick(8000000);
    LL_SetSystemCoreClock(8000000);
}


/*******************************************************************************
//  Function   : init_systemclock_pll_on
//  Description: 使能 PLL 并恢复 72MHz 系统时钟
//  Param      : None
//  Return     : None
//  Others     : 使用 8MHz HSI 作为 PLL 输入源；
//               配置 PLL 9 倍频并等待稳定；
//               设置 Flash 等待周期；
//               切换 SYSCLK 至 PLL；
//               恢复 72MHz 系统时基及 SysTick 中断
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void init_systemclock_pll_on(void)
{
    /* 使能 HSI 并配置为 8MHz。 */
    LL_RCC_HSI_Enable();
    LL_RCC_HSI_SetCalibFreq(LL_RCC_HSICALIBRATION_8MHz);

    /* 等待 HSI 时钟稳定。 */
    while (LL_RCC_HSI_IsReady() != 1)
    {
    }

    /* 将系统时钟切换至 HSISYS。 */
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_HSISYS);

    /* 等待系统时钟切换完成。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_HSISYS)
    {
    }

    /* 禁止 PLL，以便重新配置倍频参数。 */
    LL_RCC_PLL_Disable();

    /* 等待 PLL 完全关闭。 */
    while (LL_RCC_PLL_IsReady() != 0)
    {
    }

    /* 使用 HSI 作为 PLL 输入，配置 9 倍频。 */
    LL_RCC_PLL_SetMainSource(LL_RCC_PLLSOURCE_HSI);
    LL_RCC_PLL_SetMulFactor(LL_RCC_PLL_MUL9);

    /* 启动 PLL。 */
    LL_RCC_PLL_Enable();

    /* 等待 PLL 时钟稳定。 */
    while (LL_RCC_PLL_IsReady() != 1)
    {
    }

    /* 配置 Flash 等待周期。 */
    LL_FLASH_SetLatency(LL_FLASH_LATENCY_2);

    /* 等待 Flash 等待周期配置完成。 */
    while (LL_FLASH_GetLatency() != LL_FLASH_LATENCY_2)
    {
    }

    /* AHB 时钟不分频。 */
    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);

    /* 将系统主时钟切换至 PLL。 */
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);

    /* 等待系统时钟切换完成。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL)
    {
    }

    /* APB1 时钟不分频。 */
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_1);

    /* 恢复 72MHz 对应的系统时基。 */
    LL_Init1msTick(72000000);
    LL_SetSystemCoreClock(72000000);

    /* 重新使能 SysTick 中断。 */
    LL_SYSTICK_EnableIT();
}


/*******************************************************************************
//  Function   : enter_stop_mode
//  Description: 执行深度低功耗循环及唤醒来源判定
//  Param      : None
//  Return     : None
//  Others     : 检查调用上下文及全局中断状态；
//               保存 SysTick、PRIMASK 及调试配置；
//               关闭系统节拍并切换至 8MHz HSI；
//               使用 WFI 进入深度低功耗循环；
//               看门狗启用时通过 LPTIM 定时唤醒刷新；
//               临时开放中断，使 EXTI 回调记录唤醒来源；
//               调用 sleep_rouse_rule() 判断本次唤醒有效性；
//               唤醒被拒绝时继续进入低功耗；
//               唤醒有效时恢复 72MHz 时钟及原系统状态
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void enter_stop_mode(void)
{
    uint32_t primask;
    uint32_t systick_ctrl;
    uint32_t debug_ctrl;

    /*
     * 进入低功耗前检查执行上下文：
     * 1. 不允许在中断服务程序中调用；
     * 2. 不允许在全局中断已屏蔽状态下调用。
     */
    primask = __get_PRIMASK();

    if ((__get_IPSR() != 0U) || (primask != 0U))
    {
        APP_ErrorHandler();
        return;
    }

    /* 关闭全局中断，进入休眠准备临界区。 */
    __disable_irq();

    /* 保存 SysTick 与调试寄存器状态。 */
    systick_ctrl = SysTick->CTRL;
    debug_ctrl   = DBGMCU->CR;

    /*
     * 禁止 SysTick 计数和中断。
     * 休眠期间不累计软件系统运行时间。
     */
    CLEAR_BIT(SysTick->CTRL,SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk);

    /* 清除尚未处理的 SysTick 中断请求。 */
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

    /* 禁止调试器保持 STOP 模式时钟。 */
    CLEAR_BIT(DBGMCU->CR, DBGMCU_CR_DBG_STOP);

    /* 将系统时钟切换至 8MHz HSI，并关闭 PLL。 */
    init_systemclock_pll_off();

    /* 默认保持休眠，直到外部中断请求退出。 */
    sleep_ctrl.lock_sleep = true;

    /* 清除进入本次休眠前记录的唤醒来源。 */
    sleep_ctrl.rouse.data = 0;

    do
    {
#if SYSTEM_WDG_EN
        /*
         * 看门狗启用时，重新安排下一次定时唤醒。
         * 使用 LPTIM 定时唤醒后刷新独立看门狗。
         */
        lptim_stop();

        /* 清除 LPTIM 自动重装载匹配标志。 */
        LL_LPTIM_ClearFLAG_ARRM(LPTIM);

        /* 清除 LPTIM 中断挂起请求。 */
        NVIC_ClearPendingIRQ(LPTIM1_IRQn);

        /* 进入低功耗前刷新看门狗。 */
        bsp_wdg_Refresh();

        /* 启动 LPTIM 定时唤醒。 */
        lptim_start();
#endif

        /*
         * 进入 DLPR 深度低功耗并通过 WFI 等待唤醒。
         * 此时全局中断仍被屏蔽，ISR 尚未执行。
         */
        enter_sleep();

#if SYSTEM_WDG_EN
        /* 低功耗返回后刷新看门狗。 */
        bsp_wdg_Refresh();
#endif

        /*
         * 短暂解除全局中断屏蔽。
         *
         * 允许挂起的 EXTI 和 LPTIM 中断执行回调，
         * 更新唤醒来源及 lock_sleep 状态。
         *
         * 回调处理完成后重新屏蔽中断，
         * 以便在受控状态下判断是否退出休眠。
         */
        __enable_irq();
        __ISB();
        __disable_irq();

        /*
         * 根据电池 SOC、唤醒来源及实时 GPIO 电平，
         * 判断本次唤醒是否有效。
         *
         * 唤醒无效时重新设置 lock_sleep，
         * 下一轮继续执行低功耗等待。
         */
        sleep_rouse_rule();

    } while (sleep_ctrl.lock_sleep);

#if SYSTEM_WDG_EN
    /* 成功退出休眠后停止 LPTIM 定时唤醒。 */
    lptim_stop();

    /* 清除 LPTIM 自动重装载匹配标志。 */
    LL_LPTIM_ClearFLAG_ARRM(LPTIM);

    /* 清除残留的 LPTIM 中断挂起请求。 */
    NVIC_ClearPendingIRQ(LPTIM1_IRQn);
#endif

    /* 重新启动 PLL，恢复 72MHz 系统时钟。 */
    init_systemclock_pll_on();

    /* 恢复休眠前保存的调试寄存器状态。 */
    DBGMCU->CR = debug_ctrl;

    /* 清除 SysTick 当前计数值。 */
    SysTick->VAL = 0U;

    /*
     * 恢复进入休眠前的 SysTick 控制状态。
     * 休眠经过的时间不补偿到软件运行计时。
     */
    SysTick->CTRL = systick_ctrl & (SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_CLKSOURCE_Msk);

    /* 同步寄存器及指令执行状态。 */
    __DSB();
    __ISB();

    /* 恢复进入休眠前的全局中断屏蔽状态。 */
    __set_PRIMASK(primask);
}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_1ms_task
//  Description: 执行系统休眠条件检测及低功耗状态管理
//  Param      : None
//  Return     : None
//  Others     : 检测电源按键释放、低电量及开机无负载休眠条件；
//               任一休眠标志有效时执行休眠准备；
//               低电量休眠前保存 BMS 数据；
//               关闭显示并配置 GPIO 低功耗状态；
//               停止 ADC、PGA、定时器及通信模块；
//               通过 WFI 循环等待并确认有效唤醒；
//               唤醒后恢复时钟、GPIO、采样和通信外设；
//               重新初始化电池采样转换模块；
//               设置 SOC 睡眠恢复标志并请求刷新显示；
//               最后清除休眠请求标志
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void sleep_1ms_task(void)
{
    /* 检测电源按键释放及 USB 断开休眠条件。 */
    sleep_power_off_handle();

    /* 检测电池低电量休眠条件。 */
    sleep_low_battery_handle();

    /* 检测设备开机且无负载休眠条件。 */
    sleep_non_loader_handle();

    /* 任意休眠触发标志有效时进入低功耗管理流程。 */
    if (sleep_ctrl.flg.data)
    {
        /*
         * 低电量触发休眠时保存 BMS 数据。
         * 具体保存内容由 app_bms_Save() 实现决定。
         */
        if (sleep_ctrl.flg.bit.low_battery_flg)
        {
            app_bms_Save();
        }

        /* 清除 AiP650E 显示内容。 */
        aip650_clear();

        /* 配置休眠期间 GPIO 状态及外部唤醒输入。 */
        gpio_sleep_open();

        /*
         * 关闭 ADC、PGA、定时器及通信模块，
         * 减少低功耗期间的外设电流消耗。
         */
        bsp_adc_Deinit();
        bsp_pga2_Deinit();
        bsp_tim1_Deinit();
        bsp_tim3_Deinit();
        bsp_tim16_Deinit();
        fan_protocol_Deinit();

        /*
         * 进入深度低功耗循环。
         * 根据外部中断唤醒来源和输入保持条件决定是否退出。
         */
        enter_stop_mode();

        /*
         * 系统时钟恢复后，
         * 重新初始化 GPIO、模拟采样和相关外设。
         */
        bsp_gpio_Init();

        /* 恢复 PGA2 模拟信号放大功能。 */
        bsp_pga2_Init();

        /*
         * 重新初始化 ADC 与电池采样转换模块，
         * 然后启动 ADC 数据采集。
         */
        bsp_adc_Init();
        bms_convert_Init();
        bsp_adc_Start();

        /* 恢复 TIM3 定时器并启动计数。 */
        bsp_tim3_Init();
        bsp_tim3_Start();

        /* 恢复风机 PWM 及反馈捕获定时器。 */
        bsp_tim1_Init();

        /* 恢复雾化 PWM 定时器。 */
        bsp_tim16_Init();

        /* 恢复风机通信协议模块。 */
        fan_protocol_Init();

        /* 风机睡眠等待。 */
        fan_sleep_wait();
		
		/* 复位故障。 */
		app_protect_reset();
		
		/* 强制输出 Vout-5V。 */
		bms_key_Init();
        /*
         * 标记本次 SOC 初始化属于睡眠恢复。
         * 清除当前 SOC 初始化完成标志，
         * 由 BMS 应用层重新执行相应初始化流程。
         */
        System.soc_sleep     = true;
        bms_battery.soc_Init = false;

        /* 请求应用层刷新唤醒后的显示状态。 */
        System.logic.highlight_flg = true;
		System.logic.rouse_bms_key = true;

        /* 清除全部休眠触发标志。 */
        sleep_ctrl.flg.data = 0U;
    }
}
