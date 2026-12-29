#pragma once

namespace shutter {

int guarded(int argc, char** argv, int (*run)(int, char**));

} // namespace shutter
