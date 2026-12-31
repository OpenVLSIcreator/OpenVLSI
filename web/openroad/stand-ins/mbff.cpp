// Clustering flip-flops into ones of several bits needs OR-Tools, which is not here: cluster_flops says so
#include "mbff.h"

#include "AbstractGraphics.h"

#include "utl/Logger.h"

namespace gpl {
MBFF::MBFF(odb::dbDatabase*, sta::dbSta*, utl::Logger* log, rsz::Resizer*, int, int, int, bool, std::unique_ptr<AbstractGraphics>) { log->error(utl::GPL, 9001, "clustering flip-flops is not in the browser's OpenROAD"); }
MBFF::~MBFF() = default;
void MBFF::Run(int, float, float, float) {}
}  // namespace gpl
