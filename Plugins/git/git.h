//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2014 Eran Ifrah
// file name            : git.h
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

#include "AsyncProcess/asyncprocess.h"
#include "AsyncProcess/processreaderthread.h"
#include "clCodeLiteRemoteProcess.hpp"
#include "clResult.hpp"
#include "clTabTogglerHelper.h"
#include "cl_command_event.h"
#include "git_repos_list.h"
#include "gitentry.h"
#include "gitui.hpp"
#include "ieditor.h"
#include "plugin.h"
#include "project.h" // wxStringSet_t

#include <list>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <set>
#include <unordered_map>
#include <vector>
#include <wx/progdlg.h>
#if USE_SFTP
#include "cl_ssh.h"
#endif

class wxTerminalViewCtrl;
class clTreeCtrl;
class clCommandProcessor;
class clDiffFrame;
class GitCommitDlg;
class GitChangesProvider;

#define GIT_TAB_NAME "Git"

/**
 * @brief Fired when the repositories known to GitPlugin changed — the sub-directory scan ran
 * or DoSetRepoPath() added the primary repository to the list.
 *
 * Plugin-local event (docs/git_subrepositories.md §4.4): the producer and the consumers live
 * inside this DLL, so it is deliberately not exported from libcodelite. No payload —
 * consumers re-read GitPlugin's repository state. GitPlugin itself binds to it to re-show
 * the status-bar branch of the repository the branch UI follows.
 */
wxDECLARE_EVENT(wxEVT_GIT_REPOS_CHANGED, clCommandEvent);

/**
 * @brief Event-string marker the toolbar dropdowns' **All repositories** entry adds to the
 * pull / push / rebase command (multi-repo Phase 5, docs/git_subrepositories.md).
 *
 * GitPlugin strips the marker and queues the action once **per repository** instead of
 * running it in the current one alone: m_gitActionQueue is sequential and
 * gitAction::workingDirectory carries the target of every entry, so no per-repository
 * re-entry point is needed.
 */
inline const wxString kGitAllReposMarker("@@all-repositories@@");

/**
 * @brief State of the composite multi-repository refresh batch (action == gitRefreshBatch).
 *
 * One queue entry runs `git ls-files` (optionally), `git ls-files -m` and `git status -s`
 * once **per discovered repository** (with the repository as working directory) and updates
 * the per-repository modified-files cache and the Git view once, after the whole batch
 * finished. The state is held by std::shared_ptr so that the copies GitPlugin takes of the
 * queue entry while processing keep referring to the same state.
 */
struct ReposRefreshBatch {
    struct Repo {
        wxString root;          ///< the repository the steps run in
        wxString statusOutput;  ///< collected output of `git status -s`
        wxString listAllOutput; ///< collected output of `git ls-files` (includeListAll only)
        /// collected output of `git ls-files -m`, absolute paths — kept **per repository** so
        /// the branch-switch guard sees only the files of the repository it switches
        wxStringSet_t modifiedFiles;
        bool failed = false; ///< a step hit fatal/error output: the repo was skipped
    };

    std::vector<Repo> repos;       ///< the repositories of GitReposList, in list order
    size_t repoIdx = 0;            ///< the repository the running step belongs to
    int step = 0;                  ///< 0 = ls-files (only when includeListAll), 1 = ls-files -m, 2 = status
    bool includeListAll = false;   ///< run `git ls-files` per repo too (InitDefaults / DoRefreshView)
    bool started = false;          ///< the first step was launched (see the restart handling)
    bool restartRequested = false; ///< a newer refresh arrived while running: re-read every repo
};

class gitAction
{
public:
    int action = 0;
    wxString arguments;
    wxString workingDirectory;
    /// Set for action == GitPlugin::gitRefreshBatch only: the shared state of the batch
    std::shared_ptr<ReposRefreshBatch> batch;

public:
    gitAction() = default;
    gitAction(int act, const wxString& args)
        : action(act)
        , arguments(args)
    {
    }
    ~gitAction() = default;
};

class GitView;
class GitCommitListDlg;

struct GitCmd {
    wxString baseCommand;
    size_t processFlags;

    GitCmd(const wxString& cmd, size_t console)
        : baseCommand(cmd)
        , processFlags(console)
    {
    }
    GitCmd()
        : processFlags(IProcessCreateDefault)
    {
    }
    using Vec_t = std::vector<GitCmd>;
};

class GitPlugin : public IPlugin
{
    friend class GitView;
    friend class GitCommitListDlg;
    friend class GitCommitDlg;

    using IntMap_t = std::map<int, int>;
    enum {
        gitNone = 0,
        gitUpdateRemotes,
        gitListAll,
        gitListModified,
        gitListRemotes,
        gitAddFile,
        gitDeleteFile,
        gitDiffFile,
        gitDiffFileExternal,
        gitDiffRepoCommit,
        gitDiffRepoShow,
        gitResetFile,
        gitResetRepo,
        gitPull,
        gitPush,
        gitCommit,
        gitBranchCreate,
        gitBranchCurrent,
        gitBranchList,
        gitBranchListRemote,
        gitBranchSwitch,
        gitBranchSwitchRemote,
        gitCommitList,
        gitBlame,
        gitBlameSummary,
        gitRevlist,
        gitRebase,
        gitGarbageCollection,
        gitClone,
        gitStatus,
        gitUndoAdd,
        gitRmFiles,
        gitApplyPatch,
        gitRevertCommit,
        gitStash,
        gitStashPop,
        gitConfig,
        /// Composite refresh: runs ls-files / ls-files -m / status -s once per repository
        /// (see ReposRefreshBatch), instead of the plain single-repo list actions
        gitRefreshBatch,
    };

    /// Local branches **per repository** (the repository's own current branch already
    /// removed), keyed by normalized repository root like m_branches. Fetched once per
    /// repository by AddDefaultActions() and re-fetched after a branch create/switch in that
    /// repository — no git run is needed when the editor moves to another repository
    std::unordered_map<wxString, wxArrayString> m_localBranchLists;
    /// Remote branches **per repository** (same fetch rule as m_localBranchLists)
    std::unordered_map<wxString, wxArrayString> m_remoteBranchLists;
    /// Modified files (`git ls-files -m`, absolute paths) **per repository**, keyed by
    /// normalized repository root, so the "Modified files found! Commit them first"
    /// branch-switch guard checks only the repository it is about to switch
    std::unordered_map<wxString, wxStringSet_t> m_modifiedFiles;
    bool m_addedFiles;
    wxArrayString m_remotes;
    wxColour m_colourTrackedFile;
    wxColour m_colourDiffFile;
    wxString m_pathGITExecutable;
    wxString m_pathGITKExecutable;
    wxString m_repositoryDirectory;
    wxString m_userEnteredRepositoryDirectory;
    /// Repositories discovered in the workspace sub-directories. Empty when the scan is off
    /// or for remote workspaces. m_repositoryDirectory stays the primary repo.
    GitReposList m_repos;
    /// True when the sub-directory repository scan is enabled for the current workspace
    /// (the tri-state auto setting resolves to on only when the workspace root is not a repo)
    bool m_subReposEnabled = false;
    /// Current branch **per repository** (`git branch --no-color` output parsed), keyed by
    /// normalized repository root (see RepoKey())
    std::unordered_map<wxString, wxString> m_branches;
    /// m_branches of the **primary** repository — a mirror kept so the code paths still
    /// bound to the primary repository (the pull/rebase prompt) work without churn
    wxString m_currentBranch;
    std::list<gitAction> m_gitActionQueue;
    wxTimer m_progressTimer;
    // The file watcher may send many wxEVT_FILE_MODIFIED / wxEVT_FILE_NOT_FOUND events (an AI agent, a build, ...).
    // They are collected, and the view is refreshed once they stop. See OnWatchedFileChanged()
    wxTimer m_fileEventsTimer;
    // Incremented each time a refresh of the view is queued (RefreshFileListView())
    size_t m_viewRefreshCount = 0;
    // The value of m_viewRefreshCount when the last file event arrived
    size_t m_viewRefreshCountAtLastFileEvent = 0;
    wxString m_progressMessage;
    wxString m_commandOutput;
    bool m_bActionRequiresTreUpdate;
    IProcess* m_process;
    wxEvtHandler* m_eventHandler;
    clToolBar* m_pluginToolbar;
    wxMenu* m_pluginMenu;
    IntMap_t m_treeImageMapping;
    int m_baseImageCount;
    GitView* m_console;
    wxString m_workspace_file;
    GitCommitListDlg* m_commitListDlg;
    /// The repository m_commitListDlg was created for: the dialog binds to its working
    /// directory, so it is destroyed + recreated when a commit list is requested for another
    /// repository (multi-repo Phase 5, see CommitListDlgFor())
    wxString m_commitListDlgRepo;
    wxArrayString m_filesSelected;
    wxString m_selectedFolder;
    clCommandProcessor* m_commandProcessor;
    std::unordered_map<wxString, std::vector<wxString>>
        m_blameMap; // contains file: comment per line (extracted from the 'git blame' info)
    size_t m_configFlags = 0;
    wxString m_lastBlameMessage;
    bool m_isRemoteWorkspace = false;
    // "Show change markers in editor and minimap" setting (git.conf, default: on)
    bool m_showChangeMarkers = true;
    // Computes the per-file git change markers (vs HEAD) and posts wxEVT_GIT_FILE_CHANGES
    std::unique_ptr<GitChangesProvider> m_changesProvider;
    wxString m_remoteWorkspaceAccount;
    clCodeLiteRemoteProcess m_remoteProcess;
    wxString m_codeliteRemoteScriptPath;
    bool m_isEnabled = false;
    GitCommitDlg* m_commitDialog{nullptr};

#if USE_SFTP
    clSSH::Ptr_t m_ssh;
#endif

private:
    void StartCodeLiteRemote();
    void ClearCodeLiteRemoteInfo();
    /// Shows HEAD-vs-working-copy diff of @p fileName. @p repoRoot is the repository that
    /// owns the file (empty = the primary repository); @p fileName is resolved against it.
    /// Returns the diff frame (an already-open tab with the same title is reselected), or
    /// nullptr when the diff cannot be shown (remote workspace without SFTP)
    clDiffFrame* DoShowDiffViewer(const wxString& headFile, const wxString& fileName, const wxString& repoRoot);
    void DoExecuteCommands(const GitCmd::Vec_t& commands, const wxString& workingDir);
    bool
    DoExecuteCommandSync(const wxString& command, wxString* commandOutput, const wxString& workingDir = wxEmptyString);

    void InitDefaults();
    void AddDefaultActions();
    void LoadDefaultGitCommands(GitEntry& data, bool overwrite = false);
    void ProcessGitActionQueue();
    /// Shows the commit dialog for @p repo — the repository the diff came from and the one
    /// being committed (multi-repo Phase 5): the log commands below and the gitCommit action
    /// that carries the resulting commitArgs run there
    void DoShowCommitDialog(const wxString& diff, wxString& commitArgs, const wxString& repo);
    void DoRefreshView(bool ensureVisible);

    // ---- multi-repository support ----
    /// Queues the composite per-repository refresh (gitRefreshBatch), or reuses the one that
    /// is already waiting: at most a single refresh batch may sit in the queue, so a burst of
    /// refresh requests does not spawn a fresh wave of git processes per repository
    void RequestReposRefresh(bool includeListAll);
    /// Collects the output of the finished step of the running refresh batch and advances it.
    /// A fatal/error output only skips its repository — one broken repo must not starve the
    /// healthy ones
    void HandleReposBatchTerminated(std::list<gitAction>::iterator batchIt);
    /// Starts the next step/repository of the batch, restarts it when a newer refresh arrived
    /// mid-batch, or finalizes it when every repository was visited
    void ContinueOrFinalizeReposBatch(std::list<gitAction>::iterator batchIt);
    /// Applies the accumulated batch results: modified-files cache, file-tree update, view
    void FinalizeReposRefresh(std::list<gitAction>::iterator batchIt);
    /// The plain action id (gitListAll / gitListModified / gitStatus) of the batch's current step
    static int BatchStepCommand(const ReposRefreshBatch& batch);
    /// Groups @p absPaths by the repository that owns each path (files outside every known
    /// repository are dropped). One git command per group, with the repo as working directory
    std::vector<std::pair<wxString, wxArrayString>> GroupFilesByRepo(const wxArrayString& absPaths) const;
    /// Like GroupFilesByRepo(), but files that no registered repository owns are grouped
    /// under their own folder: the command runs there and git locates the repository itself
    /// (the fallback the file context menu used before the multi-repo routing — used while the
    /// plugin has no registered repository at all)
    std::vector<std::pair<wxString, wxArrayString>> GroupFilesByRepoOrFolder(const wxArrayString& absPaths) const;

    /// The repositories whole-workspace commands iterate over: the discovered list, or the
    /// primary repository when no list exists (plain single-repo workspace, remote workspace)
    std::vector<wxString> ActionableRepos() const;
    /// Queues @p action once per repository (gitAction::workingDirectory carries the target,
    /// the queue runs the entries sequentially) — the toolbar dropdowns' "All repositories"
    /// behavior (multi-repo Phase 5). A pull / rebase wraps every repository that has
    /// modified files with gitStash / gitStashPop
    void QueueActionForAllRepos(int action, const wxString& args = wxEmptyString);
    /// True when @p repo has something for `git stash` to stash: the following
    /// `git stash pop` would otherwise pop an unrelated entry from that repository's stash
    /// list, since a no-op `git stash` creates none
    bool RepoNeedsStash(const wxString& repo) const;
    /// The cached commit-list dialog, re-targeted to @p repo first when it was built for
    /// another repository: the dialog binds to its creation working directory, so without
    /// destroy + recreate it would keep showing (and reverting in) another repository
    GitCommitListDlg* CommitListDlgFor(const wxString& repo);

    /// Workspace management
    bool IsWorkspaceOpened() const;
    wxString GetCommitMessageFile() const;
    wxString FindRepositoryRoot(const wxString& starting_dir) const;
    void FinishGitListAction(const gitAction& ga);
    void ListBranchAction(const gitAction& ga);
    void GetCurrentBranchAction(const gitAction& ga);
    /// Stores the branch of one repository (the working directory the gitBranchCurrent action
    /// ran in) and updates the status bar — but only when that repository is the one the
    /// branch UI follows (ActiveRepoRoot()); otherwise the last repository of a
    /// per-repository batch would win the status bar
    void SetRepoBranch(const wxString& repo, const wxString& branch);
    /// The single write point of the status-bar branch text: m_branches of ActiveRepoRoot() —
    /// a cheap map lookup, no git run
    void UpdateStatusBarBranch();
    /// Queues the current branch plus `git branch` / `git branch -r` for @p repo: a branch
    /// create/switch in that repository invalidates its stored lists, which AddDefaultActions()
    /// otherwise fetches only for repositories missing them. The branch runs first so the
    /// re-fetched lists drop the new current branch
    void QueueBranchListRefresh(const wxString& repo);
    /// Map key of a repository root: normalized the way GitReposList stores its roots, so the
    /// primary repository (possibly a user-entered, un-normalized path) matches the scan
    /// results and the CurrentRepoRoot() answers. Remote workspaces keep their remote paths
    /// un-normalized (RealPath() would mangle them, and m_repos stays empty there anyway)
    wxString RepoKey(const wxString& repo) const;
    /// The repository the branch UI follows — status bar and branch menus: the repository of
    /// the active editor, the primary repository when no editor is open or its file belongs
    /// to no known repository
    wxString ActiveRepoRoot() const;
    /// The branches known for one repository (empty answer when never fetched / unknown repo)
    const wxArrayString& LocalBranchesOf(const wxString& repo) const;
    const wxArrayString& RemoteBranchesOf(const wxString& repo) const;
    /// The modified files of one repository (empty when unknown)
    const wxStringSet_t& RepoModifiedFiles(const wxString& repo) const;
    /// Imports new/changed files of one repository (the `git ls-files` output
    /// @p listAllOutput of @p repoRoot) into the active project
    void UpdateFileTree(const wxString& repoRoot, const wxString& listAllOutput);

    void ShowProgress(const wxString& message);
    void HideProgress();
    void DoCleanup();
    void DoAddFiles(const wxArrayString& files);
    void DoResetFiles(const wxArrayString& files);
    void DoShowDiffsForFiles(const wxArrayString& files, bool useFileAsBase = false);
    /// Selects the repository the plugin works with: explicit @p repo_path, else the
    /// user-entered path, else the result of the upward FindRepositoryRoot() search, else
    /// the shallowest repository discovered by the sub-directory scan (m_repos).
    /// @p refreshQueue is false when the caller primes the git action queue itself
    /// (InitDefaults()), so a workspace load does not queue the default batch twice
    void DoSetRepoPath(const wxString& repo_path = wxEmptyString, bool refreshQueue = true);
    /// Re-runs the sub-directory repository scan for the current workspace into m_repos and
    /// updates m_subReposEnabled (git.conf ScanSubRepos / SubReposDepth). Skipped for
    /// remote workspaces. Must run before DoSetRepoPath()
    void DoScanSubRepos();
    /// The workspace name for the per-workspace git.conf keys (file name of the .workspace
    /// file, without extension — identical to what IManager::GetWorkspace()->
    /// GetWorkspaceFileName().GetName() used to return whenever that was populated, so
    /// existing git.conf entries keep matching). Derived from the plugin's own
    /// m_workspace_file instead: it is set from the wxEVT_WORKSPACE_OPENED string, and the
    /// workspace object's file name can be empty for workspaces whose file the workspace
    /// object does not track — while m_workspace_file is also what the scan root
    /// (GetDirFromPath(m_workspace_file)) is based on, so name and root always agree.
    /// Returns "" when no workspace is open
    wxString WorkspaceName() const;
    void DoRecoverFromGitCommandError(bool clear_queue = true);
    void DoLoadBlameInfo(bool clearCache);
    void DoUpdateBlameInfo(const wxString& info, const wxString& fullpath);
    void DoAnyFileModified();
    DECLARE_EVENT_TABLE()

    // Event handlers
    void OnProgressTimer(wxTimerEvent& Event);
    void OnProcessTerminated(clProcessEvent& event);
    void OnProcessOutput(clProcessEvent& event);
    void OnFileMenu(clContextMenuEvent& event);
    void OnFolderMenu(clContextMenuEvent& event);

    void OnSideBarPageChanged(clCommandEvent& event);

    void OnFileCreated(clFileSystemEvent& event);
    void OnReplaceInFiles(clFileSystemEvent& event);
    void OnEditorChanged(wxCommandEvent& event);
    void OnFileSaved(clCommandEvent& e);
    void OnFileModifiedExternally(clFileSystemEvent& e);
    void OnWatchedFileChanged(clFileSystemEvent& e);
    void OnFileEventsTimer(wxTimerEvent& e);
    /// Reload the blame info, the list of modified files and the view. Unlike DoAnyFileModified(), it also works in a
    /// remote workspace
    void DoRefreshModifiedFiles();
    void OnFilesAddedToProject(clCommandEvent& e);
    void OnFilesRemovedFromProject(clCommandEvent& e);
    void OnWorkspaceLoaded(clWorkspaceEvent& e);
    void OnWorkspaceClosed(clWorkspaceEvent& e);
    void OnWorkspaceConfigurationChanged(wxCommandEvent& e);
    void OnMainFrameTitle(clCommandEvent& e);
    void OnSettings(wxCommandEvent& e);
    void OnFileDiffSelected(wxCommandEvent& e);
    /// wxEVT_GIT_MARKER_CLICKED consumer: the editor's git change-marker bar was double-clicked —
    /// opens the HEAD-vs-file diff scrolled to the clicked hunk
    void OnGitMarkerClicked(clCommandEvent& e);
    void OnFileResetSelected(wxCommandEvent& e);
    void OnFileAddSelected(wxCommandEvent& e);
    void OnSwitchLocalBranch(wxCommandEvent& e);
    void OnSwitchRemoteBranch(wxCommandEvent& e);
    void OnCreateBranch(wxCommandEvent& e);
    void OnCommit(wxCommandEvent& e);
    void OnCommitList(wxCommandEvent& e);
    void OnShowDiffs(wxCommandEvent& e);
    void OnApplyPatch(wxCommandEvent& e);
    void OnPush(wxCommandEvent& e);
    void OnRebase(wxCommandEvent& e);
    void OnPull(wxCommandEvent& e);
    void OnResetRepository(wxCommandEvent& e);
    void OnStartGitk(wxCommandEvent& e);
    void OnStartGitkUI(wxUpdateUIEvent& e);
    void OnListModified(wxCommandEvent& e);
    void OnGitBlame(wxCommandEvent& e);
    void OnRefresh(wxCommandEvent& e);
    void OnGarbageColletion(wxCommandEvent& e);
    void OnOpenMSYSGit(wxCommandEvent& e);
    void OnActiveProjectChanged(clProjectSettingsEvent& event);
    void OnFileCommitListSelected(wxCommandEvent& e);
    void OnFileGitBlame(wxCommandEvent& event);
    void OnAppActivated(wxCommandEvent& event);
    void OnUpdateNavBar(clCodeCompletionEvent& event);
    void OnEditorClosed(wxCommandEvent& event);
    void OnEnableGitRepoExists(wxUpdateUIEvent& e);
    void OnClone(wxCommandEvent& e);

    // Event handlers from folder context menu
    void OnFolderPullRebase(wxCommandEvent& event);
    void OnFolderCommit(wxCommandEvent& event);
    void OnFolderPush(wxCommandEvent& event);
    void OnFolderStash(wxCommandEvent& event);
    void OnFolderStashPop(wxCommandEvent& event);
    void OnFolderGitBash(wxCommandEvent& event);

    // Respond to local events
    void OnGitActionDone(clSourceControlEvent& event);

    // Editor events forwarded to the git-change-markers provider
    void OnFileLoadedForMarkers(clCommandEvent& e);
    void OnEditorModifiedForMarkers(clCommandEvent& e);
    void OnInitDoneForMarkers(wxCommandEvent& e);
    void OnGitConfigChanged(wxCommandEvent& e);
    /// wxEVT_GIT_REPOS_CHANGED consumer: the repository list changed, re-show the status-bar
    /// branch of the repository the branch UI follows
    void OnReposChanged(clCommandEvent& e);
    /// Applies the show-change-markers setting and clears / refreshes the overlays on an
    /// on<->off transition. Idempotent.
    void DoUpdateChangeMarkersSetting(bool show);
    bool HandleErrorsOnRemoteRepo(const wxString& output) const;

    // Remote callbacks
    void OnFindPath(clCommandEvent& event);
    void OpenURLInBrowser(const wxString& url);

    /// Looks for a stale `index.lock` in the git directory of @p repoRoot (empty = the primary
    /// repository). The git directory is resolved correctly for worktrees / submodules, where
    /// .git is a "gitdir: <path>" file
    std::optional<wxString> CheckForIndexLock(const wxString& repoRoot = wxEmptyString) const;

public:
    GitPlugin(IManager* manager);
    ~GitPlugin() override = default;

    const wxString& GetRepositoryPath() const { return m_repositoryDirectory; }
    void WorkspaceClosed();

    bool IsRemoteWorkspace() const { return m_isRemoteWorkspace; }

    /// The "show change markers" git setting (used by GitChangesProvider)
    bool IsShowChangeMarkers() const { return m_showChangeMarkers; }

    /// Path of the configured git executable (used by GitChangesProvider)
    const wxString& GetGitExecutablePath() const { return m_pathGITExecutable; }

    /**
     * @brief create git process and return the process handle
     */
    IProcess* AsyncRunGit(wxEvtHandler* handler,
                          const wxString& git_args,
                          size_t create_flags,
                          const wxString& working_directory,
                          bool logMessage = false);
    /**
     * @brief create a git process and direct the output to a callback
     */
    void AsyncRunGitWithCallback(const wxString& git_args,
                                 std::function<void(const wxString&)> callback,
                                 size_t create_flags,
                                 const wxString& working_directory,
                                 bool logMessage = false);
    /**
     * @brief is git enabled for the current workspace?
     */
    bool IsGitEnabled() const;

    /**
     * @brief open a file given by its full (absolute) path. The rows of the Git view carry
     * absolute paths together with the repository they belong to, so nothing is joined with
     * the repository path here anymore
     */
    IEditor* OpenFile(const wxString& fullPathFile);

    /**
     * @brief fetch the next 100 commits (skip 'skip' first commits)
     * and show them in the commit list dialog
     * @param skip number of first commits to skip
     * @param workingDir the repository to fetch the history from — the commit-list dialog
     * passes its own binding (multi-repo Phase 5), so paging / filtering a second
     * repository's history cannot run in the primary one
     */
    void FetchNextCommits(int skip, const wxString& args, const wxString& workingDir);

    GitView* GetConsole() { return m_console; }
    IProcess* GetProcess() { return m_process; }
    clCommandProcessor* GetFolderProcess() { return m_commandProcessor; }

    IManager* GetManager() { return m_mgr; }

    /**
     * @brief The repository that owns @p absFilePath — longest-prefix match against the
     * repositories known to the plugin (GitReposList). Returns an empty string when the path
     * belongs to no repository: callers must then skip / disable the action instead of
     * running it against the primary repository (which would show an empty diff or add
     * nothing, silently doing the wrong thing)
     */
    wxString RepoRootForFile(const wxString& absFilePath) const;

    /// The repository of the file in the active editor (empty when none / outside every repo)
    wxString CurrentRepoRoot() const;

    /// True when the workspace has more than one repository
    bool IsMultiRepo() const { return m_repos.HasMultipleRepos(); }

    void ShowDiff(const wxArrayString& files) { DoShowDiffsForFiles(files); }
    /// @p file is @b absolute; @p repo is the repository it belongs to (empty = the primary
    /// one) — the difftool command runs inside that repository
    void ShowExternalDiff(const wxString& file, const wxString& tool, const wxString& repo = wxEmptyString);

    void ApplyPatch(const wxString& filename, const wxString& extraFlags);
    /// Runs `git add` once per repository that owns at least one of the (@b absolute) @p files
    void AddFiles(const wxArrayString& files) { DoAddFiles(files); }

    /// Reverts @p commitId inside @p repo — the repository the commit-list dialog that
    /// triggered it is bound to (multi-repo Phase 5: the revert must not run in the primary
    /// repository when the dialog shows another repository's history)
    void RevertCommit(const wxString& repo, const wxString& commitId);

    void ResetFiles(const wxArrayString& files) { DoResetFiles(files); }

    void UndoAddFiles(const wxArrayString& files);

    void RefreshFileListView();
    /**
     * @brief display a message in the console
     * used by outside classes e.g. GitDiffDlg
     * @param message to display
     */
    void DisplayMessage(const wxString& message) const;

    /// Runs git blame on @p args — a path relative to @p repoRoot, the repository that owns
    /// the file (empty @p repoRoot = the primary repository, the old single-repo behavior)
    void DoGitBlame(const wxString& args, const wxString& repoRoot); // Called by OnGitBlame or the git blame dialog
    /// Path of the active editor's file relative to its own repository (empty when none or
    /// outside every known repository)
    wxString GetEditorRelativeFilepath() const; // Called by OnGitBlame or the git blame dialog

    /**
     * @brief simple git command executioin completed. Display its output etc
     */
    void OnCommandOutput(clCommandEvent& event);
    void OnCommandEnded(clCommandEvent& event);

    TerminalHost* GetOrCreateGitTerminal();

    wxString PrependGitExec(const wxString& args);

    //--------------------------------------------
    // Abstract methods
    //--------------------------------------------
    void CreateToolBar(clToolBarGeneric* toolbar) override;
    void CreatePluginMenu(wxMenu* pluginsMenu) override;
    void HookPopupMenu(wxMenu* menu, MenuType type) override;
    void UnPlug() override;
};
