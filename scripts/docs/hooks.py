# SPDX-License-Identifier: GPL-2.0-or-later
"""MkDocs hooks. The reference pages are generated (reference.py), so their edit button opens the
source file their words come from. A click on a picture opens it full size."""

import re

EFFECTS = "tree/main/engine/graph/descriptions"
BINDINGS = "edit/main/engine/bindings/BindingDescriptions.cpp"


def on_page_context(context, page, config, nav):
    path = page.file.src_uri
    if path.startswith("reference/effects/"):
        page.edit_url = f"{config.repo_url.rstrip('/')}/{EFFECTS}"
    elif path == "reference/index.md":
        page.edit_url = None
    elif path.startswith("reference/"):
        page.edit_url = f"{config.repo_url.rstrip('/')}/{BINDINGS}"
    return context


def on_page_content(html, page, config, files):
    return re.sub(r'<img [^>]*src="([^"]+)"[^>]*>', r'<a href="\1">\g<0></a>', html)
