// SPDX-License-Identifier: GPL-2.0-or-later
// tubarig-render: offline render of a Rig over a WAV. Stub until Step 2a;
// --swap-test arrives in Step 3a.
#include <yup_core/yup_core.h>

#include <cstdio>
#include <cstring>

int main (int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--version") == 0)
        {
            std::printf ("tubarig-render 0.1.0\n");
            return 0;
        }

        if (std::strcmp (argv[i], "--swap-test") == 0)
        {
            std::fprintf (stderr, "tubarig-render: --swap-test is not implemented yet (Step 3a)\n");
            return 1;
        }
    }

    std::fprintf (stderr, "usage: tubarig-render --version | --swap-test\n"
                          "(rendering a Rig JSON over a WAV arrives in Step 2a)\n");
    return 2;
}
