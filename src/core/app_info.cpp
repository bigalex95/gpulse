// Anchor translation unit so gpulse_core has at least one source until later tasks add more.
#include "app_info.hpp"

static_assert(!gp::kAppName.empty(), "APP_NAME must not be empty");
static_assert(!gp::kVersion.empty(), "PROJECT_VERSION must not be empty");
