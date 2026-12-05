//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : git_repos_list.cpp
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

#include "git_repos_list.h"

#include "fileutils.h"

#include <algorithm>
#include <unordered_set>
#include <wx/arrstr.h>
#include <wx/dir.h>
#include <wx/filename.h>

namespace
{
/// Folders that Discover() never enters: installed npm packages can ship a .git folder.
/// Hidden folders (".git" itself, caches, ...) are skipped by their leading dot.
const std::vector<wxString> kSkipFolderNames = {wxT("node_modules")};

/// Upper bound on the number of directories visited by Discover(), so that a huge tree
/// cannot block the UI
constexpr size_t kMaxVisitedDirs = 5000;

/// True for folder names the scan must not enter
bool IsSkippedFolder(const wxString& name)
{
    if (name.StartsWith(wxT("."))) {
        return true;
    }
    for (const auto& skip : kSkipFolderNames) {
#ifdef __WXMSW__
        if (name.CmpNoCase(skip) == 0) {
#else
        if (name == skip) {
#endif
            return true;
        }
    }
    return false;
}

/// Path comparison: the file system is case-insensitive on Windows
bool PathEq(const wxString& a, const wxString& b)
{
#ifdef __WXMSW__
    return a.CmpNoCase(b) == 0;
#else
    return a == b;
#endif
}

/// Number of path separators, used to sort shallow paths first
size_t PathDepth(const wxString& path) { return std::count(path.begin(), path.end(), wxUniChar('/')); }

/// True when path equals prefix or lies inside the prefix directory — matched on directory
/// boundaries only (/foo/bar matches the prefix /foo, /foo/ba does not), case-insensitive on
/// Windows. Both sides must be normalized (GitReposList::NormalizePath)
bool IsSameOrInside(const wxString& path, const wxString& prefix)
{
    if (path.length() < prefix.length() || !PathEq(path.Left(prefix.length()), prefix)) {
        return false;
    }
    if (path.length() == prefix.length()) {
        return true;
    }
    return path[prefix.length()] == '/' || prefix.EndsWith("/");
}

} // namespace

wxString GitReposList::NormalizePath(const wxString& path)
{
    if (path.empty()) {
        return wxEmptyString;
    }
    // RealPath() resolves symlinks where the OS can, and returns non-existent paths
    // unchanged. Beware: on Windows it may change the drive-letter case or return a UNC
    // path — this is the single place that normalizes, and RepoFor() applies it to the
    // queries too, so both sides of the match always agree
    wxString normalized = FileUtils::RealPath(path);
    if (normalized.empty()) {
        normalized = path;
    }
    wxString full = wxFileName(normalized).GetFullPath(wxPATH_UNIX);
    // No trailing slash — except on a drive root ("C:/"), which has no other spelling
    while (full.length() > 1 && full.EndsWith(wxT("/")) && !(full.length() == 3 && full[1] == ':')) {
        full.RemoveLast();
    }
    return full;
}

bool GitReposList::Add(const wxString& repoPath)
{
    const wxString normalized = NormalizePath(repoPath);
    if (normalized.empty()) {
        return false;
    }
    for (const auto& repo : m_repos) {
        if (PathEq(repo, normalized)) {
            return false;
        }
    }
    m_repos.push_back(normalized);
    SortRepos();
    return true;
}

void GitReposList::Discover(const wxString& workspacePath, int maxDepth, const wxArrayString& excludePaths)
{
    Clear();

    const wxString ws = NormalizePath(workspacePath);
    if (ws.empty() || !wxFileName::DirExists(ws)) {
        return;
    }

    // Normalize the exclude list once: full paths are used as they are, relative entries are
    // taken relative to the workspace folder. An entry pointing below a scanned folder
    // excludes just that sub-tree, one outside the workspace is inert
    std::vector<wxString> excludes;
    for (const auto& entry : excludePaths) {
        if (entry.empty()) {
            continue;
        }
        wxFileName f(entry);
        if (f.IsRelative()) {
            f = wxFileName(ws, entry);
        }
        const wxString excl = NormalizePath(f.GetFullPath());
        if (!excl.empty()) {
            excludes.push_back(excl);
        }
    }

    struct Item {
        wxString m_dir;
        int m_depth;
    };

    // Breadth-first walk over the directory tree. `visited` holds the normalized paths, so
    // a symlink to a folder that was already seen (or a symlink loop) is entered once only
    std::vector<Item> queue;
    std::unordered_set<wxString> visited;
    queue.push_back({ws, 0});
    visited.insert(ws);

    size_t budget = kMaxVisitedDirs;
    for (size_t i = 0; i < queue.size() && budget > 0; ++i) {
        --budget;
        // Copy, not reference: the child loop below push_back()s into queue, which may
        // reallocate the vector and dangle a reference into it
        const wxString dir = queue[i].m_dir;

        // A folder with a .git entry is a repository — .git can be a folder **or** a file
        // (git worktrees / submodules), the same rule as GitPlugin::FindRepositoryRoot()
        const wxFileName gitEntry(dir, wxT(".git"));
        if (wxFileName::DirExists(gitEntry.GetFullPath()) || wxFileName::FileExists(gitEntry.GetFullPath())) {
            Add(dir);
        }

        if (queue[i].m_depth >= maxDepth) {
            continue;
        }

        wxDir d(dir);
        if (!d.IsOpened()) {
            continue;
        }
        wxString childName;
        bool cont = d.GetFirst(&childName, wxEmptyString, wxDIR_DIRS | wxDIR_HIDDEN);
        while (cont) {
            if (!IsSkippedFolder(childName)) {
                const wxString child = NormalizePath(dir + wxFILE_SEP_PATH_UNIX + childName);
                bool excluded = false;
                for (const auto& excl : excludes) {
                    if (IsSameOrInside(child, excl)) {
                        excluded = true;
                        break;
                    }
                }
                if (!excluded && !child.empty() && visited.insert(child).second) {
                    queue.push_back({child, queue[i].m_depth + 1});
                }
            }
            cont = d.GetNext(&childName);
        }
    }
}

wxString GitReposList::RepoFor(const wxString& absPathOrDir) const
{
    const wxString path = NormalizePath(absPathOrDir);
    if (path.empty()) {
        return wxEmptyString;
    }

    wxString best;
    for (const auto& repo : m_repos) {
        if (path.length() < repo.length() || !PathEq(path.Left(repo.length()), repo)) {
            continue;
        }
        if (path.length() > repo.length()) {
            // Match on directory boundaries only: /foo/bar must not match /foo/ba
            const bool repoEndsWithSep = repo.Last() == '/';
            const bool childFollows = path[repo.length()] == '/';
            if (!repoEndsWithSep && !childFollows) {
                continue;
            }
        }
        if (repo.length() > best.length()) {
            best = repo;
        }
    }
    return best;
}

void GitReposList::SortRepos()
{
    // Shallow paths first: a parent always has fewer separators than its children, so this
    // ordering keeps parents before children. ShallowestRepo() relies on it
    std::sort(m_repos.begin(), m_repos.end(), [](const wxString& a, const wxString& b) {
        const size_t da = PathDepth(a);
        const size_t db = PathDepth(b);
        if (da != db) {
            return da < db;
        }
        return a.CmpNoCase(b) < 0;
    });
}
