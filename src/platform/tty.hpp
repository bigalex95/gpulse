#pragma once

namespace gp {

// True when both stdin and stdout are terminals (not piped or redirected).
bool is_interactive_terminal();

}  // namespace gp
