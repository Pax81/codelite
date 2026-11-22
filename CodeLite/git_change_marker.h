//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : git_change_marker.h
//
// -------------------------------------------------------------------------
// A
//              _____           _      _     _ _
//             /  __ \         | |    | |   (_) |
//             | /  \/ ___   __| | ___| |    _| |_ ___
//             | |    / _ \ / _  |/ _ \ |   | | __/ _ )
//             | \__/\ (_) | (_| |  __/ |___| | ||  __/
//              \____/\___/ \__,_|\___\_____/_|\__\___|
//
//                                                  F i l e
//
//    This program is free software; you can redistribute it and/or modify
//    it under the terms of the GNU General Public License as published by
//    the Free Software Foundation; either version 2 of the License, or
//    (at your option) any later version.
//
//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include <wx/colour.h>

/**
 * @brief A single git change marker, as reported against the file's HEAD revision.
 *
 * This is plain data shared between the git plugin (data owner), the editor overlay
 * (clEditor) and the minimap (clStyledTextCtrlMiniMap). It is intentionally free of
 * any export macro so all three libraries can use it.
 */
enum class ChangeType {
    Added,    ///< line exists in the buffer, not in HEAD (green bar, full line height)
    Modified, ///< line was changed compared to HEAD (blue bar, full line height)
    Deleted,  ///< content was deleted right below the line (red bar at the line's bottom edge)
};

struct ChangeMarker {
    /// 0-based document line number. For ChangeType::Deleted this is the buffer line
    /// *above* the deletion; -1 means "deletion above the first line" (drawn at line 0's
    /// top edge).
    int m_line = -1;
    ChangeType m_type = ChangeType::Added;

    bool operator<(const ChangeMarker& other) const
    {
        if (m_line != other.m_line) {
            return m_line < other.m_line;
        }
        return static_cast<int>(m_type) < static_cast<int>(other.m_type);
    }
};

using ChangeMarkers = std::vector<ChangeMarker>;

/**
 * @brief the three colours used to draw the git change markers,
 * resolved from the current editor theme (see clEditor::GetChangeMarkerColors()).
 */
struct ChangeMarkerColors {
    wxColour added;    ///< colour for ChangeType::Added
    wxColour modified; ///< colour for ChangeType::Modified
    wxColour deleted;  ///< colour for ChangeType::Deleted
};
