// SPDX-License-Identifier: GPL-2.0-or-later
#include "BackupRing.h"

namespace tubarig::presets
{

BackupRing::BackupRing (yup::File dir, yup::String s, yup::String ext, int n)
    : directory (std::move (dir))
    , stem (std::move (s))
    , extension (std::move (ext))
    , size (std::max (1, n))
{
}

yup::File BackupRing::getBackup (int number) const
{
    return directory.getChildFile (stem + "." + yup::String (number).paddedLeft ('0', 2) + extension);
}

int BackupRing::getNumBackups() const
{
    int n = 0;
    for (int i = 1; i <= size; ++i)
        n += getBackup (i).existsAsFile() ? 1 : 0;
    return n;
}

bool BackupRing::push (const yup::File& source)
{
    if (! source.existsAsFile() || (getBackup (1).existsAsFile() && getBackup (1).hasIdenticalContentTo (source)))
        return false;
    if (directory.createDirectory().failed())
        return false;

    getBackup (size).deleteFile();
    for (int i = size - 1; i >= 1; --i)
        if (getBackup (i).existsAsFile())
            getBackup (i).moveFileTo (getBackup (i + 1));
    return source.copyFileTo (getBackup (1));
}

} // namespace tubarig::presets
