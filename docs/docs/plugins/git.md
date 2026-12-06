# Git Plugin

## Preface
---

This document covers the basic usage of the git plugin within CodeLite. It's not intended to be a replacement for a good git tutorial; 
you still need to know what git is and how to use it before working with the plugin.

## Prerequisites
---

For the plugin to work, git needs to be installed:

OS | How to install?
-------|---------
Ubuntu / Debian | `sudo apt-get install git`
macOS | `brew install git`
Windows | [Download git from here][1]


## Basic functionality
---

When loading a workspace into CodeLite, CodeLite notifies the git plugin that a workspace is loaded; the plugin will try to set its root folder to the workspace path. 
By default the path tracked by the git plugin is the path to the workspace file, but this can be modified by the user from the `Git` tab in CodeLite's `Output View`

The git plugin will refresh its view after every Save operation; 
i.e. when a file is saved, the git command line `git status -s` is executed and the results displayed in the tree view. 

## Commands supported by the git plugin
---

The following commands are supported by the git plugin (either from the toolbar at the top of the git view or from the `Plugins` &#8594;  `Git` menu): 

- Git clone - clone an existing repository
- Apply patch
- Add file - add an untracked file to the repository, or 'stage' an altered file
- Reset file - revert all local changes done to a file
- Refresh view - equal to running the command `git status -s`
- Reset repository - this is the equivalent of running the `git reset --hard` command
- Pull remote changes - pull remote changes to your local repository and (optionally) perform a rebase
- Commit local changes - commit local changes to your local git repo
- Push local changes - push your committed local changes to the remote repo
- Create local branch
- Switch to local branch
- Show current diff - displays a list of modified files in our repository and view the changes in the diff view `git diff`
- Browse commit history - opens up a dialog with all the commit history. In addition you can right click a commit and revert it

![git console](images/git_console.png)

## Change markers in the editor and minimap
---

With the git plugin installed, CodeLite shows which lines of the open files differ from the last commit (`HEAD`), in the
style of VS Code:

| Change vs `HEAD` | Editor (left edge, in front of the gutter) | Minimap (right edge) |
|---|---|---|
| Added line(s) | green bar, full line height | green bar |
| Modified line(s) | blue bar, full line height | blue bar |
| Deleted content | red marker at the boundary after the line above the deletion | red bar |
| Untracked / new file | all lines green | all lines green |
| File not in a git repository | nothing | nothing |

The markers are updated when a file is opened, activated, saved, reloaded from disk, typed in (debounced by 500 ms) and
after git operations (commit, checkout, refresh, ...). The diff always runs against `HEAD` (working buffer vs last
commit), never against the index.

**Double-click a bar** to open the diff view of that file (`HEAD` vs the file on disk) in a tab, scrolled to the hunk you
clicked and with that hunk highlighted on both sides. You do not have to hit the thin bar exactly: the double-click works
in a band a little wider than the bar itself, in the left part of the fold margin. This works on saved files only: while
the file has unsaved changes, a double-click on a bar does nothing extra. A double-click **does not fold**: the code block
stays exactly as it was. A **single click** in that band keeps the normal fold margin behaviour and folds or unfolds the
line - after a short delay (the double-click time), because a press there waits to see whether it is the first press of a
double-click.

The feature can be turned off in the git plugin settings (menu `Plugins` &#8594; `Git` &#8594; `Settings...`), via the checkbox
"Show change markers in editor and minimap" (default: on).

Known limitations (v1):

- **Remote (SFTP) workspaces:** disabled.
- **Renamed / copied files** (`R `/`C ` in `git status`) are shown as entirely added.
- **Undo back to the saved state** (without saving) may keep stale markers until the next keystroke, save, tab switch or
  file reload.
- **Large files** (buffers over ~2 MB) are skipped.
- **Binary, ignored and untracked-but-deleted files** show no markers; a file deleted from disk while still open hides
  its markers.
- **Diff tab reuse:** the double-click tab is identified by the file's name and extension only, not by its folder - two
  same-named files in different folders share one tab, and re-double-clicking after editing and saving reuses the tab
  that is already open (refresh the diff view to see the new content).
- **Single view mode:** with the diff view saved in single view, the tab opens at the first hunk instead of jumping to
  the clicked one.
- **Untracked / new files:** double-clicking a bar does nothing, there is no `HEAD` version to compare with - the same
  as the "Diff HEAD" menu action.

 [1]: https://gitforwindows.org/
