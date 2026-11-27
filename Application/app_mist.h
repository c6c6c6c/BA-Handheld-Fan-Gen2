
/**
 ***********************************************************************************************************************
 * @file    app_mist.h
 * @brief   雾化片应用层控制接口，提供初始化、启停及周期追频任务
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-21
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

#ifndef _APP_MIST_H_
#define _APP_MIST_H_

#include "main.h"
#include "mist_ctrl.h"

typedef enum
{
    MIST_MODE_CLOSE = 0,
    MIST_MODE_CONTINUE,
    MIST_MODE_PULSATING,
    MIST_MODE_NUM
}mist_mode_enum_t;


typedef struct
{
	mist_mode_enum_t runMode;
}mist_t;

extern mist_ctrl_t mist_ctrl;
/* Function declarations ---------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_mist_Init
//  Description: 初始化雾化片追频控制模块
//  Param      : None
//  Return     : None
//  Others     : 绑定追频算法参数及底层 PWM 接口，初始化后保持雾化片停止状态
//  Author     : Leo Chen 2026-10-21
*******************************************************************************/
void app_mist_Init(void);


/*******************************************************************************
//  Function   : app_mist_task
//  Description: 执行雾化片 PWM 控制及自动追频周期任务
//  Param      : None
//  Return     : None
//  Others     : 根据系统控制模式选择固定 PWM 输出、自动追频或停止输出；
//               自动追频模式下使用最新 ADC 滤波结果执行追频算法
//  Author     : Leo Chen 2026-10-21
*******************************************************************************/
void app_mist_1ms_task(void);

/*******************************************************************************
//  Function   : app_mist_1ms_task
//  Description: 执行雾化片 PWM 控制及自动追频 1ms 周期任务
//  Param      : None
//  Return     : None
//  Others     : 根据雾化工作模式执行对应控制逻辑；
//               PULSATING 模式使用固定频率及周期性占空比控制；
//               CONTINUE 模式通过 ADC 采样值执行自动追频；
//               CLOSE 模式关闭 PWM 占空比并清零雾化时间；
//               当目标频率或占空比发生变化时更新 TIM16 PWM；
//               仅在硬件配置成功后保存最新 PWM 参数
//  Author     : Leo Chen 2026-10-21
*******************************************************************************/
void app_mist_setMode(mist_mode_enum_t mode);


#endif /* _APP_MIST_H_ */
