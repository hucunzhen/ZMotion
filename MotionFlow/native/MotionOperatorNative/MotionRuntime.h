#pragma once

#include "MotionBoard.h"

/** 流程运行与 UI 轮询共用的板卡状态（Studio 单实例）。 */
MotionBoard& SharedMotionBoard();