// 探针使用操作系统记录的整个进程峰值工作集，单位为 MiB。
#pragma once
#include <QJsonObject>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#include <stdexcept>
#endif

inline void recordPeakWorkingSet(QJsonObject& output) {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS memory{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory))) throw std::runtime_error("Cannot read peak working set");
    output["peak_working_set_mib"]=double(memory.PeakWorkingSetSize)/(1024.*1024.);
#else
    Q_UNUSED(output)
#endif
}
