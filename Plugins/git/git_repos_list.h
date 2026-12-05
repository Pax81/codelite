//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : git_repos_list.h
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
#include <wx/arrstr.h>
#include <wx/string.h>

/**
 * @brief Discovers git repositories inside a workspace folder and answers which repository
 * owns a given path (longest-prefix match).
 *
 * Pure logic: no UI and no git process, so it is unit-testable from Tests/PluginTest.
 * All stored paths are normalized (FileUtils::RealPath, forward slashes, no trailing
 * slash) and matching happens on directory boundaries only, case-insensitively on Windows.
 */
class GitReposList
{
public:
    /// Scan workspacePath and up to maxDepth sub-levels for folders that contain a .git
    /// entry — the .git can be a folder **or** a file (git worktrees and submodules store
    /// a .git file; same rule as GitPlugin::FindRepositoryRoot()). The workspace root
    /// itself is added when it is a repo, so RepoFor() resolves files of the root repo too.
    /// Hidden folders and folders from a fixed skip list (at least node_modules) are never
    /// entered, duplicate RealPath() hits (symlinks) are dropped and the walk is bounded
    /// by a budget of visited directories. excludePaths (the per-workspace
    /// "SubReposExclude" setting — full paths, or paths relative to workspacePath) name
    /// folders the walk never enters either. Clears any previous content.
    void Discover(const wxString& workspacePath, int maxDepth, const wxArrayString& excludePaths = {});

    /// Add a single repository to the list (normalized + deduplicated).
    /// Returns true when it was added, false when it was already known or invalid.
    bool Add(const wxString& repoPath);

    /// Longest-prefix match. Returns an empty string when the path is inside no repository.
    wxString RepoFor(const wxString& absPathOrDir) const;

    /// All known repositories, sorted, parents before children
    const std::vector<wxString>& GetRepos() const { return m_repos; }

    /// The repository closest to the workspace root (= GetRepos().front()), empty when the
    /// list is empty
    wxString ShallowestRepo() const { return m_repos.empty() ? wxString() : m_repos.front(); }

    bool HasMultipleRepos() const { return m_repos.size() > 1; }
    bool IsEmpty() const { return m_repos.empty(); }
    size_t GetCount() const { return m_repos.size(); }
    void Clear() { m_repos.clear(); }

    /// Normalization used for both the stored roots and the RepoFor() queries:
    /// FileUtils::RealPath, forward slashes, no trailing slash
    static wxString NormalizePath(const wxString& path);

private:
    /// Keeps the list sorted: shallow repos first (so parents before children), then by name
    void SortRepos();

private:
    std::vector<wxString> m_repos; ///< normalized repository roots, sorted
};
