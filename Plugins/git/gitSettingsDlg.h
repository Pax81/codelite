//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2014 Eran Ifrah
// file name            : gitSettingsDlg.h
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

//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2011 by René Kraus (aka upCASE)
//
//////////////////////////////////////////////////////////////////////////////

#pragma once

#include "git.h"
#include "gitui.hpp"

class GitSettingsDlg : public GitSettingsDlgBase
{
    wxString m_userEnteredRepoPath;
    const wxString m_projectNameHash;
    /// The workspace whose sub-repository scan settings this dialog edits (they are stored per
    /// workspace, not per workspace + project hash). Empty (remote workspaces) = no such
    /// settings: the Sub-Repos page is then removed from the treebook
    const wxString m_workspaceName;

    // The scan settings as they were when the dialog opened, to detect a change on OK
    wxString m_initialScanSubRepos;
    int m_initialSubReposDepth = 3;
    wxArrayString m_initialSubReposExclude;
    wxArrayString m_initialSubReposInclude;
    bool m_scanSettingsChanged = false;

public:
    GitSettingsDlg(wxWindow* parent,
                   const wxString& localRepoPath,
                   const wxString& userEnteredRepoPath,
                   const wxString& projectNameHash,
                   const wxString& workspaceName);
    ~GitSettingsDlg() override = default;

    const wxString GetNewGitRepoPath() const { return m_userEnteredRepoPath; }

    /// True when the OK click changed any of the per-workspace sub-repository scan settings
    bool IsScanSettingsChanged() const { return m_scanSettingsChanged; }

protected:
    void OnLocalRepoUI(wxUpdateUIEvent& event) override;
    void OnOK(wxCommandEvent& event) override;
    void OnAddSubRepoExclude(wxCommandEvent& event) override;
    void OnRemoveSubRepoExclude(wxCommandEvent& event) override;
    void OnAddSubRepoInclude(wxCommandEvent& event) override;
    void OnRemoveSubRepoInclude(wxCommandEvent& event) override;
};
