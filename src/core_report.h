#pragma once
#include "core.h"

namespace ss {

enum class ReportFormat { Csv, Text, Json };
enum class ReportSort { Size, Modified, Name };

struct ReportOptions {
    ReportFormat format = ReportFormat::Csv;
    ReportSort sort = ReportSort::Size;
    bool hierarchy = true;
    bool modifiedTime = false;
    int depth = 0; // 0 means all levels
};

const wchar_t* ReportExtension(ReportFormat format);
bool WriteReport(const TreeView& tree, const ReportOptions& options, const std::wstring& path);

} // namespace ss
