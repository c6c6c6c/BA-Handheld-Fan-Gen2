
/**
 ***********************************************************************************************************************
 * @file    app_system.h
 * @brief   系统运行状态、故障标志及主循环调度接口定义
 * @author  Su Jiawei
 * @version 1.0.0
 * @date    2025-09-03
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

#ifndef _APP_SYSTEM_H_
#define _APP_SYSTEM_H_

#include "main.h"
#include "app_logic.h"
#include "app_protect.h"
#include "app_io_ctrl.h"

/* Macro -------------------------------------------------------------------------------------------------------------*/
/** 系统看门狗使能配置，0=关闭，1=开启 */
#define SYSTEM_WDG_EN         1

/** 芯片唯一标识包含的 32 位字数量，共 96 位 */
#define SYSTEM_UID_WORD_COUNT 3U


/* Typedef -----------------------------------------------------------------------------------------------------------*/

/**
 * @brief 系统故障状态
 * @note  每个故障标志占用 1 位：
 *        0 表示正常，1 表示异常。
 */
typedef union
{
    uint16_t data;
    struct
    {
        uint16_t bms_err       : 1;           /**< BMS 电池管理故障标志 */
        uint16_t comm_err      : 1;           /**< 通信故障标志 */
        uint16_t ntc_err       : 2;           /**< NTC 温度检测故障标志 */
		uint16_t fan_step_err  : 1;           /**< 风机启动故障标志 */
        uint16_t fan_err       : 1;           /**< 风机故障标志 */
        uint16_t mist_err      : 1;           /**< 喷雾故障标志 */
        uint16_t res           : 9;          /**< 保留位 */
    }bit;
} error_t;


/**
 * @brief 固件编译时间
 */
typedef struct
{
    uint16_t year;                    /**< 年，范围 0~9999 */
    uint8_t  month;                   /**< 月，范围 1~12 */
    uint8_t  day;                     /**< 日，范围 1~31 */
    uint8_t  hour;                    /**< 时，范围 0~23 */
    uint8_t  minute;                  /**< 分，范围 0~59 */
    uint8_t  second;                  /**< 秒，范围 0~59 */
} compile_param_t;



/**
 * @brief 系统运行状态
 * @note  保存系统故障、主循环运行间隔、芯片唯一标识、编译信息、
 *        NTC 温度、休眠标志、应用逻辑、IO 控制及保护故障状态。
 */
typedef struct
{
    uint32_t        app_flash_crc;                    /**< app 软件 flash crc校验码 */
    uint32_t        boot_flash_crc;                   /**< boot 软件 flash crc校验码 */
    uint32_t        systemLoopDelay;                  /**< 相邻两次系统主循环的时间间隔，单位 ms */
    uint32_t        unique_id[SYSTEM_UID_WORD_COUNT]; /**< 芯片 96 位唯一标识 */

    float           ntc_temp;                         /**< 当前 NTC 检测温度，单位 ℃ */
    app_logic_t     logic;                            /**< 应用层设备运行及控制逻辑状态 */

    dev_io_t        io_real;                          /**< 本周期 GPIO 输出控制状态，不表示引脚反馈 */
    dev_io_t        io_logic;                         /**< 待更新的 IO 逻辑控制值，每周期复制到 io_real 后恢复默认值 */
 
    error_t         err;                              /**< 系统故障状态 */
 
    protect_fault_t fault_real;                       /**< 实时保护故障状态 */
    protect_fault_t fault_hold;                       /**< 保持的保护故障状态 */
	
	int             fan_curr_diff;
	
	bool            soc_sleep;
 
    compile_param_t compile_param;                    /**< 固件编译日期和时间 */
} system_t;

/* External variables ------------------------------------------------------------------------------------------------*/

/** 系统全局运行状态实例 */
extern system_t System;


/* Function declarations ---------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : system_init
//  Description: 初始化系统底层驱动及应用功能模块
//  Param      : None
//  Return     : None
//  Others     : 系统启动时调用一次，依次完成底层硬件和应用模块初始化
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void system_init(void);


/*******************************************************************************
//  Function   : system_run
//  Description: 执行系统主循环及周期任务调度
//  Param      : None
//  Return     : None
//  Others     : 需要在主循环中持续调用，负责 ADC 采样处理、
//               风扇、按键、BMS、显示、通信及应用逻辑任务调度
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void system_run(void);


#endif /* _APP_SYSTEM_H_ */
