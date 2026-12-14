#include "MotionRuntime.h"

MotionBoard& SharedMotionBoard()
{
    static MotionBoard board;
    return board;
}