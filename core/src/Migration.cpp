#include "vocalcore/StateContainer.h"

namespace vc
{
// Register one step per format bump, in order: steps[0] migrates v1 -> v2, etc.
// Each step must have a golden-file test in tests/StateContainerTests.cpp.
const std::vector<StateContainer::MigrationStep>& StateContainer::migrationSteps()
{
    static const std::vector<MigrationStep> steps {};
    return steps;
}
} // namespace vc
