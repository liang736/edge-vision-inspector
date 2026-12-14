#pragma once

#include <cstdint>
#include <string>

namespace evi {

// 单调时钟（微秒/毫秒），用于耗时统计与心跳超时计算，不受系统校时影响。
uint64_t now_us();
uint64_t now_ms();

// 墙钟时间戳（Unix 毫秒），可叠加上层设置的离线时钟偏移量。
uint64_t wall_clock_ms();
void set_wall_clock_offset_ms(int64_t offset_ms);
void sync_wall_clock_ms(uint64_t target_epoch_ms);

// 格式化为本地时间 "YYYY-MM-DD HH:MM:SS"。
std::string format_timestamp(uint64_t epoch_ms);

}  // namespace evi
