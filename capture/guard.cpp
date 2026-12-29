#include "guard.h"
#include <array>
#include <cerrno>
#include <csignal>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace shutter {
int guarded(int argc, char** argv, int (*run)(int, char**)) {
    static std::array<char*, 3> again{argv[0], const_cast<char*>("--indicator"), nullptr};
    static std::array<char*, 4> last{argv[0], const_cast<char*>("--indicator"),
                                     const_cast<char*>("--plain"), nullptr};
    for (int turn = 0; turn < 3; ++turn) {
        const pid_t parent = getpid(), child = fork();
        if (child < 0)
            return run(argc, argv);
        if (child == 0) {
            prctl(PR_SET_PDEATHSIG, SIGTERM);
            if (getppid() != parent)
                return 1;
            return turn == 0 ? run(argc, argv) : turn == 1 ? run(2, again.data()) : run(3, last.data());
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
        }
        if (WIFEXITED(status))
            return WEXITSTATUS(status);
    }
    return 1;
}
} // namespace shutter
