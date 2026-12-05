//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : GitReposListTests.cpp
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

#include <doctest.h>

// clang-format off
#include "git_repos_list.h"
// clang-format on

#include <wx/file.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>

#ifndef __WXMSW__
#include <unistd.h>
#endif

#include <cctype>
#include <ctime>

namespace
{
/// A throw-away folder tree under the temp folder, removed in the destructor.
/// The root is normalized once, so every path handed out by Abs() matches what
/// GitReposList stores (RealPath may resolve the temp folder itself)
class TempTree
{
public:
    explicit TempTree(const wxString& name)
    {
        wxString base = wxStandardPaths::Get().GetTempDir();
        while (base.length() > 1 && base.EndsWith(wxT("/"))) {
            base.RemoveLast();
        }
        static int s_counter = 0;
        wxString candidate;
        for (int attempt = 0; attempt < 100 && candidate.empty(); ++attempt) {
            wxString path = wxString::Format(
                "%s/clr-%s-%d-%d-%d", base, name, (int)wxGetProcessId(), (int)::time(nullptr), ++s_counter);
            if (!wxFileName::DirExists(path) && wxFileName::Mkdir(path, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
                candidate = path;
            }
        }
        if (candidate.empty()) {
            FAIL("Could not create the temp folder under " << base.ToStdString());
        }
        m_root = GitReposList::NormalizePath(candidate);
    }
    ~TempTree() { wxFileName::Rmdir(m_root, wxPATH_RMDIR_RECURSIVE); }

    const wxString& Root() const { return m_root; }
    wxString Abs(const wxString& rel) const { return wxString(m_root) + "/" + rel; }

    void MkDir(const wxString& rel) const
    {
        REQUIRE_MESSAGE(wxFileName::Mkdir(Abs(rel), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL), rel.ToStdString());
    }
    void MkFile(const wxString& rel, const wxString& content = "x") const
    {
        wxFileName fn(Abs(rel));
        REQUIRE_MESSAGE(wxFileName::Mkdir(fn.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL), rel.ToStdString());
        wxFile f;
        REQUIRE_MESSAGE(f.Create(fn.GetFullPath()), rel.ToStdString());
        // Write(const wxString&) returns bool, not a byte count
        REQUIRE(f.Write(content));
    }
    /// A .git folder: an ordinary repository's gitdir
    void MkGitDir(const wxString& ownerRel) const { MkDir(ownerRel.IsEmpty() ? ".git" : ownerRel + "/.git"); }
    /// A .git file: the gitdir pointer of a worktree or a submodule
    void MkGitFile(const wxString& ownerRel) const
    {
        MkFile(ownerRel + "/.git", "gitdir: /elsewhere/.git/worktrees/x\n");
    }
    /// A folder symlink (POSIX only) pointing at another folder of the tree
    void MkSymlink(const wxString& linkRel, const wxString& targetRel) const
    {
#ifndef __WXMSW__
        const wxString link = Abs(linkRel);
        const wxString target = Abs(targetRel);
        REQUIRE_MESSAGE(::symlink(target.fn_str(), link.fn_str()) == 0, "creating a symlink must work on this OS");
#endif
    }

private:
    wxString m_root;
};

/// The repo list as paths relative to the tree root, for readable expectations
std::vector<wxString> RelPaths(const GitReposList& list, const wxString& root)
{
    std::vector<wxString> rel;
    for (const auto& repo : list.GetRepos()) {
        REQUIRE(repo.StartsWith(root));
        wxString r = repo.Mid(root.length());
        if (r.StartsWith("/")) {
            r = r.Mid(1);
        }
        rel.push_back(r);
    }
    return rel;
}

} // namespace

TEST_SUITE("GitReposList")
{
    TEST_CASE("Discover finds sub-directory repos and skips what must stay skipped")
    {
        TempTree tree("scan");
        tree.MkGitDir("app1");             // repo at depth 1
        tree.MkGitDir("libs/libX");        // repo at depth 2
        tree.MkGitFile("wt");              // worktree/submodule style .git file
        tree.MkGitDir("a/b/c/deep");       // depth 4: below the default scan depth
        tree.MkGitDir("node_modules/pkg"); // never entered
        tree.MkGitDir(".hidden/repo");     // hidden folder: never entered
        tree.MkFile("plain/sub/file.txt"); // no repo here

        GitReposList list;
        list.Discover(tree.Root(), 3);

        // Shallowest first, then by name; the skipped folders are simply not there
        CHECK(RelPaths(list, tree.Root()) == std::vector<wxString>({"app1", "wt", "libs/libX"}));
        // Files under a skipped or too-deep folder belong to no repo
        CHECK(list.RepoFor(tree.Abs("node_modules/pkg/index.js")).IsEmpty());
        CHECK(list.RepoFor(tree.Abs(".hidden/repo/f.cpp")).IsEmpty());
        CHECK(list.RepoFor(tree.Abs("a/b/c/deep/f.cpp")).IsEmpty());

        // With depth 4 the deep repo is found too (parents still before children)
        list.Discover(tree.Root(), 4);
        CHECK(RelPaths(list, tree.Root()) == std::vector<wxString>({"app1", "wt", "libs/libX", "a/b/c/deep"}));
    }

    TEST_CASE("Discover honors the exclude list (SubReposExclude)")
    {
        TempTree tree("exclude");
        tree.MkGitDir("app1");
        tree.MkGitDir("vendor/huge/sub-repo"); // the parent is excluded: never reached
        tree.MkGitDir("deep/nested/repo");     // the repo itself is excluded by full path

        GitReposList list;
        wxArrayString exclude;
        exclude.Add("vendor/huge");                // relative to the workspace folder
        exclude.Add(tree.Abs("deep/nested/repo")); // full path
        exclude.Add("");                           // empty entries are inert
        list.Discover(tree.Root(), 3, exclude);

        CHECK(RelPaths(list, tree.Root()) == std::vector<wxString>({"app1"}));
        CHECK(list.RepoFor(tree.Abs("vendor/huge/sub-repo/f.cpp")).IsEmpty());
        CHECK(list.RepoFor(tree.Abs("deep/nested/repo/f.cpp")).IsEmpty());

        // Without the exclude list the same scan finds all three (shallowest first, then by
        // name: the two depth-3 repos sort deep/... before vendor/...)
        list.Discover(tree.Root(), 3);
        CHECK(RelPaths(list, tree.Root()) ==
              std::vector<wxString>({"app1", "deep/nested/repo", "vendor/huge/sub-repo"}));
    }

    TEST_CASE("RepoFor routes files to the owning repo")
    {
        TempTree tree("route");
        tree.MkGitDir("app1");
        tree.MkFile("plain/file.txt");

        GitReposList list;
        list.Discover(tree.Root(), 3);

        // A file of the repo — and the repo folder itself — resolve to the repo
        CHECK(list.RepoFor(tree.Abs("app1/src/main.cpp")) == tree.Abs("app1"));
        CHECK(list.RepoFor(tree.Abs("app1")) == tree.Abs("app1"));
        // Not-yet-existing paths resolve too (prefix match, no stat of the leaf)
        CHECK(list.RepoFor(tree.Abs("app1/created/after/scan.cpp")) == tree.Abs("app1"));
        // Outside any repo -> empty (the caller must disable the action, not guess a repo)
        CHECK(list.RepoFor(tree.Abs("plain/file.txt")).IsEmpty());
        CHECK(list.RepoFor(tree.Root()).IsEmpty());
        CHECK(list.RepoFor(wxEmptyString).IsEmpty());
        // Directory boundaries only: app1x must not match app1
        CHECK(list.RepoFor(tree.Abs("app1x/file.txt")).IsEmpty());
        // A trailing slash on the query is tolerated
        CHECK(list.RepoFor(tree.Abs("app1/")) == tree.Abs("app1"));
    }

    TEST_CASE("The workspace root repo is found, nested repos are kept and win the match")
    {
        TempTree tree("nested");
        tree.MkGitDir("");             // the workspace root itself is a repo
        tree.MkGitDir("external/foo"); // nested repo / submodule

        GitReposList list;
        list.Discover(tree.Root(), 3);

        CHECK(RelPaths(list, tree.Root()) == std::vector<wxString>({"", "external/foo"}));
        CHECK(list.HasMultipleRepos());
        // Parents before children: the root repo is first, and is the shallowest
        CHECK(list.GetRepos().front() == tree.Root());
        CHECK(list.ShallowestRepo() == tree.Root());
        // Longest prefix match: a file of the nested repo belongs to the nested repo
        CHECK(list.RepoFor(tree.Abs("external/foo/src/a.cpp")) == tree.Abs("external/foo"));
        CHECK(list.RepoFor(tree.Abs("readme.txt")) == tree.Root());
    }

    TEST_CASE("maxDepth 0 checks the workspace root only")
    {
        TempTree tree("depth0");
        tree.MkGitDir("");
        tree.MkGitDir("app1");

        GitReposList list;
        list.Discover(tree.Root(), 0);
        CHECK(list.GetCount() == 1);
        CHECK(list.ShallowestRepo() == tree.Root());
    }

    TEST_CASE("Add normalizes and deduplicates")
    {
        TempTree tree("add");
        tree.MkGitDir("app1");

        GitReposList list;
        CHECK(list.Add(tree.Abs("app1")));
        CHECK_FALSE(list.Add(tree.Abs("app1")));
        // A trailing slash is dropped by the normalization, so this is the same repo
        CHECK_FALSE(list.Add(tree.Abs("app1") + "/"));
        CHECK_FALSE(list.Add(wxEmptyString));
        CHECK(list.GetCount() == 1);
        CHECK(list.ShallowestRepo() == tree.Abs("app1"));
        CHECK(list.RepoFor(tree.Abs("app1/f.cpp")) == tree.Abs("app1"));
    }

    TEST_CASE("Discover of empty or invalid paths yields an empty list and clears the old one")
    {
        TempTree tree("reset");
        tree.MkGitDir("app1");

        GitReposList list;
        list.Discover(tree.Root(), 3);
        REQUIRE(list.GetCount() == 1);

        list.Discover(wxEmptyString, 3);
        CHECK(list.IsEmpty());

        list.Discover(tree.Abs("no-such-folder"), 3);
        CHECK(list.IsEmpty());

        list.Discover(tree.Root(), 3);
        REQUIRE(list.GetCount() == 1);
        list.Clear();
        CHECK(list.IsEmpty());
        CHECK(list.ShallowestRepo().IsEmpty());
    }

    TEST_CASE("A symlinked sub-folder is entered (and listed) once")
    {
#ifndef __WXMSW__
        TempTree tree("symlink");
        tree.MkGitDir("sub");
        tree.MkFile("sub/real.txt");

        // A folder symlink pointing at the (already scanned) sub-folder
        tree.MkSymlink("link", "sub");

        GitReposList list;
        list.Discover(tree.Root(), 3);

        // The symlink resolves to sub, so there is still exactly one repository
        CHECK(RelPaths(list, tree.Root()) == std::vector<wxString>({"sub"}));
        // And a path taken through the symlink still resolves to the real repo folder
        CHECK(list.RepoFor(tree.Abs("link/real.txt")) == tree.Abs("sub"));
#endif
    }

#ifdef __WXMSW__
    TEST_CASE("Windows: mixed separators and drive-letter case still match")
    {
        TempTree tree("win");
        tree.MkGitDir("app1");

        GitReposList list;
        list.Discover(tree.Root(), 3);
        REQUIRE(list.GetCount() == 1);

        wxString mixed = tree.Abs("app1/main.cpp");
        mixed.Replace("/", "\\");
        CHECK(list.RepoFor(mixed) == tree.Abs("app1"));

        wxString flipped = tree.Abs("app1/main.cpp");
        flipped[0] =
            isalpha(flipped[0]) ? (islower(flipped[0]) ? toupper(flipped[0]) : tolower(flipped[0])) : flipped[0];
        CHECK(list.RepoFor(flipped) == tree.Abs("app1"));
    }
#endif
} // TEST_SUITE
