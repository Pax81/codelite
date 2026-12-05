//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2014 Eran Ifrah
// file name            : GitView.h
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

#include "CustomControls/IndicatorPanel.hpp"
#include "bitmap_loader.h"
#include "clGenericSTCStyler.h"
#include "clToolBar.h"
#include "clWorkspaceEvent.hpp"
#include "gitui.hpp"
#include "wxTerminalCtrl/wxTerminalOutputCtrl.hpp"

#include <wx/dataview.h>

class GitPlugin;
class GitView : public GitConsoleBase
{
public:
    GitView(wxWindow* parent, GitPlugin* git);
    ~GitView() override;
    void AddText(const wxString& text);
    void AddLine(const wxString& line);
    void PrintPrompt();
    bool IsVerbose() const;
    /// The repository the selected rows of the modified / unversioned file lists belong to
    /// (the first selected row carrying data), empty when nothing is selected — the toolbar
    /// Commit acts on that repository (multi-repo Phase 5)
    wxString GetSelectedRowRepo() const;
    /**
     * @brief rebuild the modified/unversioned file lists from the `git status -s` output of
     * one repository. @p repoPath is the repository @p output came from — every row carries
     * it (GitClientData) together with an absolute path, so the row handlers act on the
     * owning repository, not on the primary one. @p clearFirst must be true for the first
     * repository of a refresh batch, false to append the following ones.
     * In a multi-repository workspace each repository block starts with a **header row**
     * naming the repository in both lists. Header rows carry no GitClientData — every
     * consumer skips them — and are kept out of the selection by the selection-changed
     * guard (see DoKeepHeaderRowsUnselected())
     */
    void UpdateTreeView(const wxString& repoPath, const wxString& output, bool clearFirst = true);

    /**
     * @brief return true if there are any deleted/new/modified items
     * @return
     */
    bool IsDirty() const;

    //
    // Progress bar API
    //
    void ShowProgress(const wxString& message);
    void HideProgress();
    void UpdateProgress(unsigned long current, const wxString& message);
    bool IsProgressShown() const;
    void ShowLog();
    void SetIndent(size_t depth = 1) { m_indent = depth; }

protected:
    wxString GetIndent() const { return wxString(' ', (m_indent * 4)); }
    void OnUnversionedFileActivated(wxDataViewEvent& event) override;
    void OnUnversionedFileContextMenu(wxDataViewEvent& event) override;
    void OnUpdateUI(wxUpdateUIEvent& event) override;
    virtual void OnAddUnversionedFilesUI(wxUpdateUIEvent& event);
    virtual void OnResetFileUI(wxUpdateUIEvent& event);
    virtual void OnStclogStcChange(wxStyledTextEvent& event);
    virtual void OnApplyPatch(wxCommandEvent& event);
    void OnFileActivated(wxDataViewEvent& event) override;
    virtual void OnItemSelectedUI(wxUpdateUIEvent& event);
    virtual void OnResetFile(wxCommandEvent& event);
    virtual void OnAddUnstagedFiles(wxCommandEvent& event);
    void OnContextMenu(wxDataViewEvent& event) override;
    virtual void OnStopGitProcessUI(wxUpdateUIEvent& event);
    virtual void OnClearGitLogUI(wxUpdateUIEvent& event);
    virtual void OnClearGitLog(wxCommandEvent& event);

    virtual void OnStopGitProcess(wxCommandEvent& event);
    virtual void OnOpenUnversionedFiles(wxCommandEvent& event);
    virtual void OnAddUnversionedFiles(wxCommandEvent& event);
    virtual void OnDeleteUnversionedFiles(wxCommandEvent& event);
    void OnSysColoursChanged(clCommandEvent& event);

    void OnOpenFile(wxCommandEvent& e);
    void OnWorkspaceClosed(clWorkspaceEvent& e);
    void OnConfigurationChanged(wxCommandEvent& e);
    wxString GetPrompt() const;
    bool IsPatternFound(const wxString& buffer, const std::unordered_set<wxString>& m) const;
    bool HasAnsiEscapeSequences(const wxString& buffer) const;
    /// The repository label shown on a header row: the path of @p repoPath relative to the
    /// workspace folder (its full path when it lives outside it, its folder name when it
    /// **is** the workspace folder)
    wxString GetRepoDisplayName(const wxString& repoPath) const;
    /// Drop repository header rows (the rows without GitClientData) from @p list's selection:
    /// wxWidgets 3.3 cannot mark a wxDataViewListCtrl row unselectable, so they are removed
    /// from the selection as soon as one arrives there
    void DoKeepHeaderRowsUnselected(wxDataViewListCtrl* list);

    void OnGitPullDropdown(wxAuiToolBarEvent& event) { DoOnDropdown("git_pull", event.GetToolId(), event); }
    void OnGitRebaseDropdown(wxAuiToolBarEvent& event) { DoOnDropdown("git_rebase", event.GetToolId(), event); }
    /// Push has no configurable command variants: its dropdown only appears in multi-repo
    /// workspaces, offering the "All repositories" push (multi-repo Phase 5)
    void OnGitPushDropdown(wxAuiToolBarEvent& event) { DoOnDropdown("git_push", event.GetToolId(), event); }

    void DoOnDropdown(const wxString& commandName, int id, const wxAuiToolBarEvent& event);
    void OnDropDownMenuEvent(wxCommandEvent& e);
    /// Runs the toolbar command @p toolId on the git plugin: a plain click when @p commandString
    /// is empty, the "All repositories" variant when it carries kGitAllReposMarker (multi-repo
    /// Phase 5)
    void DoDispatchToolbarCommand(int toolId, const wxString& commandString = wxEmptyString);
    /// Handler of the dropdown menus' "All repositories" entry (multi-repo Phase 5)
    void OnAllReposMenuEvent(wxCommandEvent& e);
    void Clear();
    void OnOutputViewTabChanged(clCommandEvent& event);

private:
    wxArrayString GetSelectedUnversionedFiles() const;
    wxArrayString GetSelectedModifiedFiles() const;

    GitPlugin* m_git = nullptr;
    bool m_isVerbose = false;
    BitmapLoader* m_bitmapLoader = nullptr;
    wxBitmap m_modifiedBmp;
    wxBitmap m_untrackedBmp;
    wxBitmap m_folderBmp;
    wxBitmap m_newBmp;
    wxBitmap m_deleteBmp;
    size_t m_indent = 0;
    std::unordered_set<wxString> m_errorPatterns;
    std::unordered_set<wxString> m_successPatterns;
    std::unordered_set<wxString> m_warningPatterns;
    wxString m_buffer;
    wxTerminalOutputCtrl* m_log_view{nullptr};
    IndicatorPanel* m_statusBar{nullptr};
    // Re-entry guard for DoKeepHeaderRowsUnselected(): Unselect() fires the selection-changed
    // event again on some platforms
    bool m_updatingHeaderSelections = false;
    // Which toolbar command the open dropdown menu belongs to — the "All repositories" entry
    // has one menu id shared by the pull / push / rebase dropdowns (multi-repo Phase 5)
    int m_allReposToolId = -1;
};
