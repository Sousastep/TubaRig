// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

namespace tubarig::presets
{

/** A ring of numbered backups (PLAN_APPENDIX §A7): <stem>.01<ext> is the newest,
    <stem>.<size><ext> the oldest. Main thread. */
class BackupRing
{
public:
    BackupRing (yup::File directory, yup::String stem, yup::String extension, int size = 20);

    /** Copies source in as number 01, shifting the others up (the oldest drops). Skips a
        missing source or one identical to 01. True if a backup was written. */
    bool push (const yup::File& source);

    /** 1 = newest. */
    yup::File getBackup (int number) const;
    int getNumBackups() const;
    int getSize() const noexcept { return size; }

private:
    yup::File directory;
    yup::String stem, extension;
    int size;
};

} // namespace tubarig::presets
