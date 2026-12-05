//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2014 Eran Ifrah
// file name            : gitSettingsDlg.cpp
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

#include "gitSettingsDlg.h"

#include "cl_config.h"
#include "event_notifier.h"
#include "gitentry.h"
#include "windowattrmanager.h"

#include <algorithm>
#include <wx/dirdlg.h>

namespace
{
/// All items of a list box, top to bottom
wxArrayString ListBoxItems(const wxListBox* listBox)
{
    wxArrayString items;
    for (unsigned int i = 0; i < listBox->GetCount(); ++i) {
        items.Add(listBox->GetString(i));
    }
    return items;
}
} // namespace

GitSettingsDlg::GitSettingsDlg(wxWindow* parent,
                               const wxString& localRepoPath,
                               const wxString& userEnteredRepoPath,
                               const wxString& projectNameHash,
                               const wxString& workspaceName)
    : GitSettingsDlgBase(parent)
    , m_userEnteredRepoPath(userEnteredRepoPath)
    , m_projectNameHash(projectNameHash)
    , m_workspaceName(workspaceName)
{
    GitEntry data;
    data.Load();

    m_pathGIT->SetPath(data.GetGITExecutablePath());
    m_pathGITK->SetPath(data.GetGITKExecutablePath());
    m_textCtrlGitShell->ChangeValue(data.GetGitShellCommand());

    m_checkBoxLog->SetValue(data.GetFlags() & GitEntry::VerboseLog);
    m_checkBoxTerminal->SetValue(data.GetFlags() & GitEntry::ShowTerminal);
    m_checkBoxShowBlameInStatusBar->SetValue(data.IsShowBlameInfoInStatusBar());
    m_checkBoxChangeMarkers->SetValue(data.IsShowChangeMarkers());
    GitEntry::GitProperties props = GitEntry::ReadGitProperties(localRepoPath);

    m_textCtrlGlobalEmail->ChangeValue(props.global_email);
    m_textCtrlGlobalName->ChangeValue(props.global_username);
    m_textCtrlLocalEmail->ChangeValue(props.local_email);
    m_textCtrlLocalName->ChangeValue(props.local_username);
    m_dirPickerGitRepoPath->SetPath(m_userEnteredRepoPath);

    m_choiceDiffTools->SetStringSelection(data.GetDifftool());

    // The per-workspace sub-repository scan settings (GitEntry). Without a workspace name
    // (remote workspace) the settings can never be stored, so the page is made inert instead.
    // It must NOT be removed from the treebook: the GENERATED ~GitSettingsDlgBase() Unbind()s
    // the four Sub-Repos button handlers of this page — wxTreebook::DeletePage()/Destroy()
    // here would delete those controls while the dialog still lives and crash that destructor
    // (use-after-free, confirmed with gdb). Do not "clean this up" by deleting the page again
    m_initialSubReposExclude = data.GetSubReposExclude(m_workspaceName);
    m_initialSubReposInclude = data.GetSubReposInclude(m_workspaceName);
    m_initialScanSubRepos = data.GetScanSubRepos(m_workspaceName);
    // Snapshot the depth as it will be shown in the spin control, so that the clamp does not
    // look like a user change on OK
    m_initialSubReposDepth = std::max(1, std::min(data.GetSubReposDepth(m_workspaceName), 10));

    if (m_workspaceName.empty()) {
        // Disabling a wxPanel does not propagate to its children on every port (GTK yes,
        // MSW no), so disable the panel and all its direct children — every control of the
        // page is a direct child of the panel in the generated code
        m_panelSubRepos->Disable();
        for (auto& child : m_panelSubRepos->GetChildren()) {
            child->Disable();
        }
    } else {
        // Tri-state: "" = auto (shown as the mixed third state), "true" / "false" = forced
        if (m_initialScanSubRepos.IsSameAs("true", false)) {
            m_checkBoxScanSubRepos->Set3StateValue(wxCHK_CHECKED);
        } else if (m_initialScanSubRepos.IsSameAs("false", false)) {
            m_checkBoxScanSubRepos->Set3StateValue(wxCHK_UNCHECKED);
        } else {
            m_checkBoxScanSubRepos->Set3StateValue(wxCHK_UNDETERMINED);
        }
        m_spinCtrlSubReposDepth->SetValue(m_initialSubReposDepth);
        m_listBoxSubReposExclude->Set(m_initialSubReposExclude);
        m_listBoxSubReposInclude->Set(m_initialSubReposInclude);
    }

    SetName("GitSettingsDlg");
    WindowAttrManager::Load(this);
}

void GitSettingsDlg::OnOK(wxCommandEvent& event)
{
    GitEntry data;
    data.Load();

    // The sub-repository scan settings are saved on both OK paths below — the wxID_REFRESH
    // early return does not post wxEVT_GIT_CONFIG_CHANGED, same reasoning as for the change
    // markers comment further down
    if (!m_workspaceName.empty()) {
        // Get3StateValue(), not IsChecked(): the latter asserts on a 3-state checkbox
        const wxCheckBoxState state = m_checkBoxScanSubRepos->Get3StateValue();
        wxString scan;
        if (state == wxCHK_UNDETERMINED) {
            scan = wxEmptyString; // the mixed third state = auto
        } else {
            scan = state == wxCHK_CHECKED ? "true" : "false";
        }
        const int depth = m_spinCtrlSubReposDepth->GetValue();
        const wxArrayString exclude = ListBoxItems(m_listBoxSubReposExclude);
        const wxArrayString include = ListBoxItems(m_listBoxSubReposInclude);

        m_scanSettingsChanged = (scan != m_initialScanSubRepos) || (depth != m_initialSubReposDepth) ||
                                (exclude != m_initialSubReposExclude) || (include != m_initialSubReposInclude);
        if (m_scanSettingsChanged) {
            data.SetScanSubRepos(m_workspaceName, scan);
            data.SetSubReposDepth(m_workspaceName, depth);
            data.SetSubReposExclude(m_workspaceName, exclude);
            data.SetSubReposInclude(m_workspaceName, include);
        }
    }

    wxString repopath = m_dirPickerGitRepoPath->GetPath();
    // Sanity-check the entered path: we don't want /foo/bar/.git/, just /foo/bar
    if (repopath.Right(1) == "/") {
        repopath.RemoveLast();
    }
    if (repopath.Right(5) == "/.git") {
        repopath.RemoveLast(5);
    }

    if (!m_projectNameHash.empty() && (repopath != m_userEnteredRepoPath)) {
        m_userEnteredRepoPath = repopath;
        data.SetProjectUserEnteredRepoPath(repopath, m_projectNameHash);
        // Save the change-markers setting here too: this early-return path does not post
        // wxEVT_GIT_CONFIG_CHANGED, and GitPlugin::OnSettings re-reads the setting after
        // the dialog closes (also for the wxID_REFRESH return code)
        data.SetShowChangeMarkers(m_checkBoxChangeMarkers->IsChecked());
        data.Save();

        // The git repo path was changed, so we need to  flag a reload
        EndModal(wxID_REFRESH);
        return;
    };

    data.SetGITExecutablePath(m_pathGIT->GetPath());
    data.SetGITKExecutablePath(m_pathGITK->GetPath());
    data.SetGitShellCommand(m_textCtrlGitShell->GetValue());
    data.SetDifftool(m_choiceDiffTools->GetStringSelection()); // can be an empty string

    size_t flags = 0;
    if (m_checkBoxLog->IsChecked())
        flags |= GitEntry::VerboseLog;

    if (m_checkBoxTerminal->IsChecked())
        flags |= GitEntry::ShowTerminal;

    if (m_checkBoxShowBlameInStatusBar->IsChecked())
        flags |= GitEntry::ShowCommitInfo;

    data.SetFlags(flags);
    // Dedicated member, NOT a bit of the flags rebuild above (that block starts from
    // flags = 0 and would drop everything the dialog does not show)
    data.SetShowChangeMarkers(m_checkBoxChangeMarkers->IsChecked());
    data.Save();

    GitEntry::GitProperties props;
    props.global_email = m_textCtrlGlobalEmail->GetValue();
    props.global_username = m_textCtrlGlobalName->GetValue();
    props.local_email = m_textCtrlLocalEmail->GetValue();
    props.local_username = m_textCtrlLocalName->GetValue();
    GitEntry::WriteGitProperties(m_userEnteredRepoPath, props);

    // Notify about configuration changed
    wxCommandEvent evt(wxEVT_GIT_CONFIG_CHANGED);
    EventNotifier::Get()->AddPendingEvent(evt);

    EndModal(wxID_OK);
}

void GitSettingsDlg::OnLocalRepoUI(wxUpdateUIEvent& event) { event.Enable(!m_userEnteredRepoPath.IsEmpty()); }

void GitSettingsDlg::OnAddSubRepoExclude(wxCommandEvent& event)
{
    wxUnusedVar(event);
    wxDirDialog dlg(this, _("Folder to exclude from the scan"), wxEmptyString, wxDD_DIR_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }
    const wxString path = dlg.GetPath();
    if (m_listBoxSubReposExclude->FindString(path) == wxNOT_FOUND) {
        m_listBoxSubReposExclude->Append(path);
    }
}

void GitSettingsDlg::OnRemoveSubRepoExclude(wxCommandEvent& event)
{
    wxUnusedVar(event);
    const int sel = m_listBoxSubReposExclude->GetSelection();
    if (sel != wxNOT_FOUND) {
        m_listBoxSubReposExclude->Delete(sel);
    }
}

void GitSettingsDlg::OnAddSubRepoInclude(wxCommandEvent& event)
{
    wxUnusedVar(event);
    wxDirDialog dlg(this, _("Repository to always include"), wxEmptyString, wxDD_DIR_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }
    const wxString path = dlg.GetPath();
    if (m_listBoxSubReposInclude->FindString(path) == wxNOT_FOUND) {
        m_listBoxSubReposInclude->Append(path);
    }
}

void GitSettingsDlg::OnRemoveSubRepoInclude(wxCommandEvent& event)
{
    wxUnusedVar(event);
    const int sel = m_listBoxSubReposInclude->GetSelection();
    if (sel != wxNOT_FOUND) {
        m_listBoxSubReposInclude->Delete(sel);
    }
}
