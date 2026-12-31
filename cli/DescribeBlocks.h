// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>

/** tubarig-render --describe-blocks OUT.json: every block of the Rig, Bindings and Visuals canvases with
    its ports, settings and help texts, as the app shows them. The manual's block reference is made from it
    (scripts/docs/reference.py). 0 on success. */
int runDescribeBlocks (const std::string& jsonPath);
