
/**
 ***********************************************************************************************************************
 * @file    sleep.c
 * @brief   系统低功耗管理，实现休眠条件检测、唤醒来源记录、时钟切换及外设恢复
 * @author  Su Jiawei
 * @version 1.0.0
 * @date    2025-09-03
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_system.h"
#include "sleep.h"
#include "bms.h"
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

#include "fan.h"
#include "button.h"
#include "timer_base.h"

#include "fan_protocol.h"
#include "aip650e.h"


/* Macro -------------------------------------------------------------------------------------------------------------*/


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 系统休眠控制状态
 * @note  保存休眠条件计数、休眠请求、唤醒来源及休眠锁定状态。
 *
 *        flg        : 休眠触发原因；
 *        rouse      : 外部中断记录的唤醒来源；
 *        lock_sleep : 低功耗循环控制标志。
 *
 *        lock_sleep 为 true 时继续休眠循环，
 *        为 false 时请求结束休眠并恢复外设。
 */
sleep_t sleep_ctrl = {0};


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_power_off_handle
//  Description: 检测电源按键释放及 USB 断开触发的休眠条件
//  Param      : None
//  Return     : None
//  Others     : 电源按键未按下且 USB 未插入时累计等待计数；
//               超过 SYSTEM_SLEEP_POWER_OFF_DELAY_TIME 后置位休眠标志；
//               条件不满足或休眠标志已置位时清除等待计数；
//               计数按照 1ms 周期任务调用次数累计
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_power_off_handle(void)
{
    /* 判断电源按键是否释放，同时确认 USB 未插入。 */
    bool state = (botton_getCurrState(BUTTON_ITEM_POWER) != BUTTON_PRESS) 
              && (System.logic.usb_present == 0U)
              && bms_battery.soc_Init;

    /* 满足休眠条件且尚未触发该休眠标志。 */
    if (state && !sleep_ctrl.flg.bit.power_off_flg)
    {
        sleep_ctrl.power_off_count++;

        /* 等待计数超过设定阈值后触发休眠请求。 */
        if (sleep_ctrl.power_off_count > SYSTEM_SLEEP_POWER_OFF_DELAY_TIME)
        {
            sleep_ctrl.power_off_count       = 0;
            sleep_ctrl.flg.bit.power_off_flg = true;
        }
    }
    else
    {
        /* 休眠条件不满足或已触发时清除计数。 */
        sleep_ctrl.power_off_count = 0U;
    }
}


/*******************************************************************************
//  Function   : sleep_low_battery_handle
//  Description: 检测电池低电量休眠条件
//  Param      : None
//  Return     : None
//  Others     : 电池 SOC 低于 0.5% 且 USB 未插入时累计等待计数；
//               超过 SYSTEM_SLEEP_LOW_BATTERY_DELAY_TIME 后触发休眠；
//               低电量休眠标志用于通知应用层保存 BMS 数据；
//               条件不满足或休眠标志已置位时清除等待计数
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_low_battery_handle(void)
{
    /* 判断电池 SOC 是否低于阈值，同时确认 USB 未插入。 */
    bool state = (bms_battery.soc_info.soc < 0.5) 
              && (System.logic.usb_present == 0U)
              && bms_battery.soc_Init;

    /* 满足低电量休眠条件且尚未触发休眠。 */
    if (state && !sleep_ctrl.flg.bit.low_battery_flg)
    {
        sleep_ctrl.low_battery_count++;

        /* 低电量条件持续超过阈值后触发休眠。 */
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
//  Description: 检测设备关机且无负载时的休眠条件
//  Param      : None
//  Return     : None
//  Others     : 系统电源关闭、SOC 不低于 0.5%、风扇和雾化关闭，
//               且 USB 未插入时累计无负载休眠等待时间；
//               超过设定延时后置位 non_loader_flg；
//               当前实际使用 SYSTEM_SLEEP_LOW_BATTERY_DELAY_TIME
//               作为无负载休眠延时阈值
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_non_loader_handle(void)
{
    /* 判断系统是否处于关机且无负载状态。 */
    bool state =
        (System.logic.power == 1U)                              &&
        (bms_battery.soc_info.soc >= 0.5)                       &&
        (System.logic.fan_mode    == FAN_MODE_0)                &&
        (System.logic.mist_mode   == MIST_MODE_CLOSE)           &&
        (botton_getCurrState(BUTTON_ITEM_FAN)  != BUTTON_PRESS) &&
        (botton_getCurrState(BUTTON_ITEM_MIST) != BUTTON_PRESS) &&
        (System.logic.usb_present == 0U)                        &&
        (System.logic.display_soc_flg == false)                 &&
        (bms_battery.soc_Init);

    /* 满足无负载休眠条件且尚未触发休眠。 */
    if (state && !sleep_ctrl.flg.bit.non_loader_flg)
    {
        sleep_ctrl.non_loader_count++;

        /* 等待计数超过阈值后触发无负载休眠。 */
        if (sleep_ctrl.non_loader_count > SYSTEM_SLEEP_LOW_BATTERY_DELAY_TIME)
        {
            sleep_ctrl.non_loader_count       = 0;
            sleep_ctrl.flg.bit.non_loader_flg = true;
        }
    }
    else
    {
        /* 条件不满足或标志已置位时清除计数。 */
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
//               清除休眠锁定标志，请求退出低功耗循环；
//               设置 USB 唤醒来源标志；
//               外设恢复由休眠管理流程统一处理
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_usb_Callback(void)
{
    /* 请求退出休眠循环，并记录 USB 唤醒事件。 */
    sleep_ctrl.lock_sleep       = 0;
    sleep_ctrl.rouse.bit.usb_in = 1;
}


/*******************************************************************************
//  Function   : bsp_exti_mist_botton_Callback
//  Description: 雾化按键外部中断唤醒回调
//  Param      : None
//  Return     : None
//  Others     : MIST_SW 产生有效外部中断时调用；
//               清除休眠锁定标志，请求退出低功耗循环；
//               设置雾化按键唤醒来源标志；
//               是否允许完成唤醒由休眠控制策略决定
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
//               清除休眠锁定标志，请求退出低功耗循环；
//               设置风扇按键唤醒来源标志；
//               是否允许完成唤醒由休眠控制策略决定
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
//               清除休眠锁定标志，请求退出低功耗循环；
//               设置电源按键唤醒来源标志；
//               实际开关机状态由应用层电源逻辑决定
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void bsp_exti_power_Callback(void)
{
    /* 请求退出休眠循环，并记录电源按键唤醒事件。 */
    sleep_ctrl.lock_sleep      = 0;
    sleep_ctrl.rouse.bit.power = 1;
}


/* Wake-up rules -----------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_rouse_rule
//  Description: 根据电池状态、按键电平及唤醒来源判断是否继续休眠
//  Param      : None
//  Return     : None
//  Others     : 当 SOC 低于 0.5%，或电源按键输入电平为低时，
//               对本次记录的唤醒来源执行限制判断；
//               USB 和电源按键唤醒不重新设置休眠锁定；
//               仅检测到风扇或雾化按键唤醒时重新锁定休眠；
//               当前函数不负责清除唤醒来源标志；
//               实际效果取决于中断回调与本函数的执行顺序
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void sleep_rouse_rule(void)
{
	uint32_t Cnt = 0;
	if(sleep_ctrl.lock_sleep)return;
    /*
     * 判断当前是否需要限制部分按键唤醒：
     * 1. 电池 SOC 低于 0.5%；
     * 2. 或电源按键引脚当前处于低电平。
     */
    if (bms_battery.soc_info.soc < 0.5 || (LL_GPIO_ReadInputPort(POWER_SW_PORT) & POWER_SW_PIN) != 0)
    {
        /*
         * 电源按键或 USB 输入触发唤醒时，
         * 当前分支不修改休眠锁定状态。
         */
        if (sleep_ctrl.rouse.bit.power || sleep_ctrl.rouse.bit.usb_in)
        {
        }
        /*
         * 仅由风扇或雾化按键触发唤醒时，
         * 重新设置休眠锁定标志。
         */
        else if (sleep_ctrl.rouse.bit.fan_btn || sleep_ctrl.rouse.bit.mist_btn)
        {
            sleep_ctrl.lock_sleep         = 1;
            sleep_ctrl.rouse.bit.fan_btn  = 0;
            sleep_ctrl.rouse.bit.mist_btn = 0;
        }
    }

    if(sleep_ctrl.lock_sleep == 0)
    {
        while(1)
        {
			__nop();
            if((sleep_ctrl.rouse.bit.power    && (LL_GPIO_ReadInputPort(POWER_SW_PORT)   & POWER_SW_PIN) == 0)
            || (sleep_ctrl.rouse.bit.usb_in   && (LL_GPIO_ReadInputPort(BMS_USB_IN_PORT) & BMS_USB_IN_PIN))
            || (sleep_ctrl.rouse.bit.fan_btn  && (LL_GPIO_ReadInputPort(FAN_SW_PORT)     & FAN_SW_PIN)   == 0)
            || (sleep_ctrl.rouse.bit.mist_btn && (LL_GPIO_ReadInputPort(MIST_SW_PORT)    & MIST_SW_PIN)  == 0))
            {
                Cnt++;
                if(Cnt > 8000) // ≈30ms消抖
                {
                    if(sleep_ctrl.rouse.bit.power)
                    {
                        System.logic.display_soc_flg = true;
                    }
                    break;
                }
            }
            else
            {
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
//               通过 WFI 指令等待允许唤醒的中断事件；
//               从 WFI 返回后清除深度休眠选择；
//               本函数不负责系统时钟及外设恢复
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void enter_sleep(void)
{
    /* 将稳压器切换为 DLPR 低功耗模式。 */
    LL_PWR_SetVoltageRegulatorMode(LL_PWR_VOLTAGE_REGULATOR_MODE_DLPR);

    /* 使能深度睡眠选择。 */
    LL_LPM_EnableDeepSleep();

    /* 等待中断唤醒。 */
    __WFI();

    /* 唤醒返回后清除深度睡眠选择。 */
    LL_LPM_EnableSleep();
}


/*******************************************************************************
//  Function   : init_systemclock_pll_off
//  Description: 切换系统时钟至 8MHz HSI 并关闭 PLL
//  Param      : None
//  Return     : None
//  Others     : 使能 HSI 并配置为 8MHz；
//               等待 HSI 就绪后切换系统时钟；
//               关闭 PLL，并设置 AHB/APB1 不分频；
//               更新系统时钟变量和毫秒时基配置
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void init_systemclock_pll_off(void)
{
    /* 使能 HSI 并配置校准频率。 */
    LL_RCC_HSI_Enable();
    LL_RCC_HSI_SetCalibFreq(LL_RCC_HSICALIBRATION_8MHz);

    /* 等待 HSI 时钟稳定。 */
    while (LL_RCC_HSI_IsReady() != 1)
    {
    }

    /* 配置 AHB 时钟不分频。 */
    LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);

    /* 将 SYSCLK 切换至 HSISYS。 */
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_HSISYS);

    /* 等待系统时钟切换完成。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_HSISYS)
    {
    }

    /* 关闭 PLL。 */
    RCC->CR &= ~(1 << 24);

    /* 配置 APB1 时钟不分频。 */
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_1);

    /* 更新 8MHz 对应的系统时基和核心时钟变量。 */
    LL_Init1msTick(8000000);
    LL_SetSystemCoreClock(8000000);
}


/*******************************************************************************
//  Function   : init_systemclock_pll_on
//  Description: 使能 PLL 并恢复 72MHz 系统主时钟
//  Param      : None
//  Return     : None
//  Others     : 使用 8MHz HSI 作为 PLL 输入；
//               配置 9 倍频并等待 PLL 稳定；
//               配置 Flash 等待周期；
//               将 SYSCLK 切换至 PLL；
//               恢复 AHB/APB1 分频、系统时基及 SysTick 中断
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

    /* 切换系统时钟至 HSISYS。 */
    LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_HSISYS);

    /* 等待系统时钟切换完成。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_HSISYS)
    {
    }

    /* 禁止 PLL，准备重新配置倍频参数。 */
    LL_RCC_PLL_Disable();

    /* 等待 PLL 完全关闭。 */
    while (LL_RCC_PLL_IsReady() != 0)
    {
    }

    /* 使用 HSI 作为 PLL 输入，并设置 9 倍频。 */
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

    /* 等待 PLL 成为系统主时钟。 */
    while (LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL)
    {
    }

    /* APB1 时钟不分频。 */
    LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_1);

    /* 恢复 72MHz 系统毫秒时基及核心时钟变量。 */
    LL_Init1msTick(72000000);
    LL_SetSystemCoreClock(72000000);

    /* 重新使能 SysTick 中断。 */
    LL_SYSTICK_EnableIT();
}


/*******************************************************************************
//  Function   : enter_stop_mode
//  Description: 执行系统低功耗循环并处理外部唤醒
//  Param      : None
//  Return     : None
//  Others     : 检查调用上下文及中断屏蔽状态；
//               保存 SysTick、PRIMASK 及调试配置；
//               关闭系统节拍并切换至 8MHz HSI；
//               使用 WFI 循环进入深度低功耗；
//               看门狗使能时通过 LPTIM 周期唤醒刷新；
//               根据外部中断回调修改休眠锁定状态；
//               退出低功耗后恢复 72MHz 时钟及原有运行状态
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
static void enter_stop_mode(void)
{
    uint32_t primask;
    uint32_t systick_ctrl;
    uint32_t debug_ctrl;

    /*
     * 检查调用上下文。
     * 不允许从 ISR 或已关闭全局中断的临界区进入休眠。
     */
    primask = __get_PRIMASK();

    if ((__get_IPSR() != 0U) || (primask != 0U))
    {
        APP_ErrorHandler();
        return;
    }

    /* 进入临界区，避免休眠准备过程被中断打断。 */
    __disable_irq();

    /* 保存系统节拍及调试寄存器状态。 */
    systick_ctrl = SysTick->CTRL;
    debug_ctrl   = DBGMCU->CR;

    /*
     * 停止 SysTick 计数及中断。
     * 休眠期间不累计软件系统运行时间。
     */
    CLEAR_BIT(SysTick->CTRL,
              SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk);

    /* 清除尚未处理的 SysTick 中断请求。 */
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

    /* 关闭调试状态下的 STOP 模式保持功能。 */
    CLEAR_BIT(DBGMCU->CR, DBGMCU_CR_DBG_STOP);

    /* 将系统时钟切换至 8MHz HSI，并关闭 PLL。 */
    init_systemclock_pll_off();

    /* 默认保持休眠状态，等待外部中断请求退出。 */
    sleep_ctrl.lock_sleep = true;
	
	/* 清除上一轮记录的唤醒来源。 */
	sleep_ctrl.rouse.data = 0;

    do
    {
#if SYSTEM_WDG_EN
        /*
         * 看门狗使能时，重新配置 LPTIM 定时唤醒。
         * 每次进入低功耗前刷新看门狗。
         */
        lptim_stop();

        /* 清除 LPTIM 自动重装载匹配标志。 */
        LL_LPTIM_ClearFLAG_ARRM(LPTIM);

        /* 清除 LPTIM 中断挂起状态。 */
        NVIC_ClearPendingIRQ(LPTIM1_IRQn);

        /* 刷新看门狗。 */
        bsp_wdg_Refresh();

        /* 启动下一次低功耗定时唤醒。 */
        lptim_start();
#endif

        /*
         * 设置 DLPR 低功耗模式并执行 WFI。
         *
         * 当前全局中断仍被屏蔽，
         * WFI 返回时 EXTI 回调不一定已经执行。
         */
        enter_sleep();

#if SYSTEM_WDG_EN
        /* 低功耗返回后刷新看门狗。 */
        bsp_wdg_Refresh();
#endif

        /*
         * 短暂解除中断屏蔽，
         * 允许挂起的 EXTI/LPTIM 中断进入回调。
         *
         * 外部中断回调更新 rouse 和 lock_sleep，
         * 随后重新关闭中断检查休眠条件。
         */
        __enable_irq();
        __ISB();
        __disable_irq();
		
		/*
         * 根据唤醒来源判断是否继续保持休眠。
         *
         * 注意：此处仍处于中断屏蔽状态，
         * 当前代码可能尚未获得本次 EXTI 回调更新的数据。
         */
        sleep_rouse_rule();

    } while (sleep_ctrl.lock_sleep);

#if SYSTEM_WDG_EN
    /*
     * 确认退出休眠循环后，
     * 停止 LPTIM 并清理残留的定时唤醒请求。
     */
    lptim_stop();
    LL_LPTIM_ClearFLAG_ARRM(LPTIM);
    NVIC_ClearPendingIRQ(LPTIM1_IRQn);
#endif

    /* 重新启动 PLL，恢复 72MHz 系统时钟。 */
    init_systemclock_pll_on();

    /* 恢复休眠前保存的调试配置。 */
    DBGMCU->CR = debug_ctrl;

    /* 清除 SysTick 当前计数值。 */
    SysTick->VAL = 0U;

    /*
     * 恢复原 SysTick 控制状态。
     * 不补偿休眠期间经过的实际时间。
     */
    SysTick->CTRL =
        systick_ctrl & (SysTick_CTRL_ENABLE_Msk  |
                        SysTick_CTRL_TICKINT_Msk |
                        SysTick_CTRL_CLKSOURCE_Msk);

    /* 确保系统寄存器及指令状态同步。 */
    __DSB();
    __ISB();

    /* 恢复进入休眠前的全局中断屏蔽状态。 */
    __set_PRIMASK(primask);
}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sleep_1ms_task
//  Description: 执行系统休眠条件检测及外设低功耗管理
//  Param      : None
//  Return     : None
//  Others     : 检测电源按键释放、低电量及系统无负载休眠条件；
//               任一休眠标志有效时执行休眠准备流程；
//               低电量休眠前保存 BMS 数据；
//               关闭显示并设置 GPIO 低功耗状态；
//               停止 ADC、PGA、定时器及通信模块；
//               进入低功耗循环等待外部唤醒；
//               唤醒后恢复 GPIO、采样、定时器及通信模块；
//               标记 SOC 睡眠恢复状态并清除休眠请求标志
//  Author     : Chen Liang 2026-11-19
*******************************************************************************/
void sleep_1ms_task(void)
{
    /* 检测电源按键释放及 USB 断开休眠条件。 */
    sleep_power_off_handle();

    /* 检测电池低电量休眠条件。 */
    sleep_low_battery_handle();

    /* 检测设备关机且无负载休眠条件。 */
    sleep_non_loader_handle();

    /* 任一休眠条件满足时，执行低功耗处理。 */
    if (sleep_ctrl.flg.data)
    {
        /*
         * 低电量休眠前保存 BMS 数据。
         * 具体保存内容由 app_bms_Save() 实现决定。
         */
        if (sleep_ctrl.flg.bit.low_battery_flg)
        {
            app_bms_Save();
        }

        /* 清除 AiP650E 显示内容。 */
        aip650_clear();

        /* 配置休眠 GPIO 状态及外部唤醒输入。 */
        gpio_sleep_open();

        /*
         * 关闭 ADC、PGA、定时器及通信模块，
         * 降低休眠期间的外设功耗。
         */
        bsp_adc_Deinit();
        bsp_pga2_Deinit();
        bsp_tim1_Deinit();
        bsp_tim3_Deinit();
        bsp_tim16_Deinit();
        fan_protocol_Deinit();

        /*
         * 进入深度低功耗循环。
         * 外部中断请求退出后恢复正常运行。
         */
        enter_stop_mode();

        /*
         * 系统主时钟恢复后，
         * 重新初始化 GPIO、采样及通信相关外设。
         */
        bsp_gpio_Init();

        /* 恢复 PGA2 模拟信号放大功能。 */
        bsp_pga2_Init();

        /* 恢复 ADC 并重新启动采样。 */
        bsp_adc_Init();
        bsp_adc_Start();

        /* 恢复 TIM3 定时器。 */
        bsp_tim3_Init();
        bsp_tim3_Start();

        /* 恢复风扇 PWM 及反馈定时器。 */
        bsp_tim1_Init();

        /* 恢复雾化 PWM 定时器。 */
        bsp_tim16_Init();

        /* 恢复通信协议模块。 */
        fan_protocol_Init();
		

        /*
         * 标记 SOC 需要执行睡眠恢复相关处理，
         * 并清除当前电池 SOC 初始化状态。
         */
        System.soc_sleep         = true;
		System.logic.display_flg = true;
        bms_battery.soc_Init     = false;

        /* 清除全部休眠触发标志。 */
        sleep_ctrl.flg.data = 0U;
    }
}
