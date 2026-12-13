#pragma once

#include <string>
#include <vector>

#include "store/record_store.h"

namespace evi {

std::string export_records_csv(const std::vector<InspectionRecord>& records);
bool export_csv_file(const RecordStore& store, const RecordFilter& filter,
                     const std::string& out_path, std::string& err);

}  // namespace evi
