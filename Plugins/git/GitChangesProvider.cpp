//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : GitChangesProvider.cpp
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

#include "GitChangesProvider.h"

#include "AsyncProcess/asyncprocess.h"
#include "Diff/clDTL.h"
#include "StringUtils.h"
#include "clEnvironment.hpp"
#include "codelite_events.h"
#include "event_notifier.h"
#include "fileutils.h"
#include "git.h"
#include "gitentry.h"
#include "ieditor.h"
#include "imanager.h"

#include <algorithm>
#include <iterator>
#include <wx/filename.h>
#include <wx/stc/stc.h>

namespace
{
/// Files with a bigger buffer than this are skipped entirely (the vendored dtl never aborts
/// on huge input, so this is a hard requirement, not an optimization)
constexpr size_t kMaxBufferSize = 2 * 1024 * 1024;

/// The typing refresh is debounced by this amount of milliseconds
constexpr int kDebounceTimeout = 500;

const wxString kEmptyPayload(wxT("{\"empty\":true}"));

/// Output of one synchronous git command, kept as raw bytes until the process has ended
/// (decoding chunk-per-chunk could split multi-byte characters at a read boundary)
struct GitOutput {
    std::string out;
    std::string err;
    bool HasFatal() const { return err.find("fatal:") != std::string::npos; }
};

wxString DecodeRaw(const std::string& raw)
{
    wxString s(raw.c_str(), wxConvUTF8, raw.length());
    if (s.empty() && !raw.empty()) {
        s = wxString::From8BitData(raw.c_str(), raw.length());
    }
    return s;
}

bool RawContainsNul(const std::string& raw) { return raw.find('\0') != std::string::npos; }

/**
 * @brief run one git command synchronously (worker thread only!)
 *
 * Spawns git **without** the shell wrapper (no second quoting layer to get wrong), with
 * LC_ALL=C so that git's "fatal:" prefix is never localized. The exit code is not
 * available in this tree, so the caller must decide by stdout/stderr shape:
 * HasFatal() means "git is broken / command failed", empty stdout with clean stderr has a
 * defined meaning per command.
 *
 * @param cancelled when set, the running process is terminated (app shutdown)
 * @return false when the process could not be spawned at all
 */
bool RunGitSync(const wxString& gitExe,
                const std::vector<wxString>& args,
                const wxString& workingDir,
                const std::atomic<bool>& cancelled,
                GitOutput& output)
{
    clEnvList_t env;
    env.push_back(std::make_pair(wxString("LC_ALL"), wxString("C")));

    wxString exe = gitExe;
    wxString cmd = StringUtils::WrapWithQuotes(exe);
    cmd << " --no-pager";
    for (const auto& arg : args) {
        wxString a = arg;
        cmd << " " << StringUtils::WrapWithQuotes(a);
    }

    // IProcessStderrEvent: on MSW the stderr stream is merged into the stdout buffer unless
    // this flag is set — the "fatal:" decision and the raw blob both need them separate
    IProcess* proc =
        ::CreateSyncProcess(cmd, IProcessCreateSync | IProcessRawOutput | IProcessStderrEvent, workingDir, &env);
    if (!proc) {
        return false;
    }
    IProcess::Ptr_t procPtr(proc);

    wxString buff, buffErr;
    std::string rawOut, rawErr;
    while (proc->Read(buff, buffErr, rawOut, rawErr)) {
        output.out += rawOut;
        output.err += rawErr;
        rawOut.clear();
        rawErr.clear();
        if (cancelled.load()) {
            // unblocks Read() so that the worker-thread join in the provider destructor
            // does not wait for the git process to finish on its own
            proc->Terminate();
            break;
        }
    }
    return true;
}

/// Returns <filePath> relative to <root> using forward slashes, or an empty string when
/// the file is not inside the repository
wxString RelativeToRoot(const wxString& rootIn, const wxString& filePath)
{
    wxString root = rootIn;
    root.Replace("\\", "/");
    wxString file = filePath;
    file.Replace("\\", "/");

    while (root.length() > 1 && root.EndsWith("/")) {
        root.RemoveLast();
    }

    // wx 3.3 StartsWith() has no case option: compare the prefix explicitly (paths are
    // case insensitive on MSW only)
    const wxString prefix = file.Mid(0, root.length());
#ifdef __WXMSW__
    const bool inside = (file.length() > root.length()) && (prefix.CmpNoCase(root) == 0);
#else
    const bool inside = (file.length() > root.length()) && (prefix == root);
#endif
    if (!inside) {
        return wxEmptyString;
    }
    if (file[root.length()] != '/') {
        return wxEmptyString;
    }
    return file.Mid(root.length() + 1);
}

/// CRLF -> LF + strip a leading UTF-8 BOM.
/// With core.autocrlf=true the buffer has CRLF while `git cat-file blob` outputs LF; with-
/// out this normalization every line would diff as modified. clDTL splits lines strictly on
/// '\n', so a lone CR never breaks a line (accepted limitation).
/// `git cat-file blob` outputs the raw blob including a UTF-8 BOM; if the buffer strips it,
/// line 0 would diff as a false "modified".
void NormalizeForDiff(wxString& text)
{
    text.Replace("\r\n", "\n");

    static const wxUniChar bomFEFF(0xFEFF);
    static const wxUniChar bomE(0xEF), bomB(0xBB), bomBF(0xBF);
    if (!text.empty() && text[0] == bomFEFF) {
        text.Remove(0, 1);
    } else if (text.length() >= 3 && text[0] == bomE && text[1] == bomB && text[2] == bomBF) {
        // the raw bytes survived the conversion (Latin-1 fallback)
        text.Remove(0, 3);
    }
}

/// Number of lines the way clDTL tokenizes them ("a\nb\n" is 2 lines, not 3)
size_t CountBufferLines(const wxString& text)
{
    if (text.empty()) {
        return 0;
    }
    size_t newlines = 0;
    for (const auto& c : text) {
        if (c == '\n') {
            ++newlines;
        }
    }
    if (!text.EndsWith("\n")) {
        ++newlines;
    }
    return newlines;
}

void AppendLineArray(std::string& json, const char* key, const std::vector<int>& lines, bool& firstKey)
{
    if (!firstKey) {
        json += ",";
    }
    firstKey = false;

    json += key;
    json += ":[";
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) {
            json += ",";
        }
        json += std::to_string(lines[i]);
    }
    json += "]";
}

wxString
BuildMarkersJson(const std::vector<int>& added, const std::vector<int>& modified, const std::vector<int>& deletedAfter)
{
    std::string json("{");
    bool firstKey = true;
    AppendLineArray(json, "\"added\"", added, firstKey);
    AppendLineArray(json, "\"modified\"", modified, firstKey);
    AppendLineArray(json, "\"deletedAfter\"", deletedAfter, firstKey);
    json += "}";
    return wxString::FromUTF8(json);
}

/// Payload for "the file is not in HEAD": every buffer line is green
wxString AllAddedPayload(size_t lineCount)
{
    if (lineCount == 0) {
        return kEmptyPayload;
    }
    std::vector<int> lines;
    lines.reserve(lineCount);
    for (size_t i = 0; i < lineCount; ++i) {
        lines.push_back(static_cast<int>(i));
    }
    return BuildMarkersJson(lines, {}, {});
}

/// Walks the clDTL kOnePane result and classifies the changes (see the plan, Step 2):
/// - a contiguous run of non-COMMON entries is one hunk (the order of REMOVED/ADDED inside
///   a run is **not** guaranteed by dtl — grouping whole runs is required)
/// - mixed run            -> its added lines are "modified" (blue)
/// - removed-only run     -> "deleted" marker on the buffer line above the run
///                          (-1 = "above the first line")
/// - added-only run       -> those lines are "added" (green)
void ClassifyDiff(const clDTL::LineInfoVec_t& result,
                  std::vector<int>& added,
                  std::vector<int>& modified,
                  std::vector<int>& deletedAfter)
{
    int bufferLine = 0;
    size_t i = 0;
    while (i < result.size()) {
        if (result[i].m_type == clDTL::LINE_COMMON) {
            ++bufferLine;
            ++i;
            continue;
        }

        // gather the whole contiguous run
        const int hunkStartBufferLine = bufferLine;
        std::vector<int> hunkAddedLines;
        bool hasRemoved = false;
        size_t j = i;
        for (; j < result.size() && result[j].m_type != clDTL::LINE_COMMON; ++j) {
            if (result[j].m_type == clDTL::LINE_ADDED) {
                hunkAddedLines.push_back(bufferLine);
                ++bufferLine;
            } else if (result[j].m_type == clDTL::LINE_REMOVED) {
                hasRemoved = true;
            }
        }

        if (hasRemoved && !hunkAddedLines.empty()) {
            // delete + add == modified (same grouping as VS Code)
            std::copy(hunkAddedLines.begin(), hunkAddedLines.end(), std::back_inserter(modified));
        } else if (!hunkAddedLines.empty()) {
            std::copy(hunkAddedLines.begin(), hunkAddedLines.end(), std::back_inserter(added));
        } else if (hasRemoved) {
            // the red marker goes on the line *before* the deletion; -1 means "above line 0"
            deletedAfter.push_back(hunkStartBufferLine - 1);
        }
        i = j;
    }
}

IEditor::List_t GetOpenEditors(IManager* manager)
{
    IEditor::List_t editors;
    manager->GetAllEditors(editors);
    return editors;
}

} // namespace

GitChangesProvider::GitChangesProvider(GitPlugin* plugin)
    : m_plugin(plugin)
    , m_state(std::make_shared<SharedState>())
    , m_debounceTimer(&m_debounceHandler)
{
    m_debounceHandler.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { OnDebounceTimeout(); });
    m_worker = std::thread([this]() { WorkerLoop(); });
}

GitChangesProvider::~GitChangesProvider()
{
    m_debounceTimer.Stop();
    {
        std::lock_guard<std::mutex> lock(m_state->m_mutex);
        m_state->m_queue.clear();
        m_state->m_cancel = true;
    }
    m_state->m_cv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void GitChangesProvider::RequestRefresh(const wxString& absFilePath)
{
    if (!m_plugin->IsShowChangeMarkers() || m_plugin->IsRemoteWorkspace()) {
        return;
    }

    // Path key: normalize everything through FileUtils::RealPath()
    const wxString path = FileUtils::RealPath(absFilePath);
    if (path.empty()) {
        return;
    }

    IEditor* editor = nullptr;
    for (auto* e : GetOpenEditors(m_plugin->GetManager())) {
        if (FileUtils::RealPath(e->GetFileName().GetFullPath()) == path) {
            editor = e;
            break;
        }
    }
    if (!editor) {
        return;
    }
    wxStyledTextCtrl* ctrl = editor->GetCtrl();
    if (!ctrl) {
        return;
    }

    // Bump the per-file revision. Results of in-flight workers carrying an older revision
    // are dropped on delivery (workers can finish out of order).
    size_t revision = 0;
    {
        std::lock_guard<std::mutex> lock(m_state->m_mutex);
        revision = ++m_state->m_revisions[path];
    }

    // A file deleted from disk while still open must hide the markers: a worktree deletion
    // is a " D" status entry, which would fall through to the HEAD-diff step and draw wrong
    // markers from the stale buffer.
    if (!wxFileName::FileExists(path)) {
        PostMarkersPayload(path, kEmptyPayload);
        return;
    }

    // Check the size threshold **before** copying anything: a GetText() of a huge buffer on
    // the UI thread is itself too expensive
    if ((size_t)ctrl->GetTextLength() > kMaxBufferSize) {
        PostMarkersPayload(path, kEmptyPayload);
        return;
    }

    Request req;
    req.m_path = path;
    req.m_revision = revision;
    req.m_buffer = ctrl->GetText();
    req.m_gitExe = m_plugin->GetGitExecutablePath();
    Enqueue(std::move(req));
}

void GitChangesProvider::ScheduleRefresh(const wxString& absFilePath)
{
    if (!m_plugin->IsShowChangeMarkers() || m_plugin->IsRemoteWorkspace()) {
        return;
    }
    m_debouncePaths.insert(FileUtils::RealPath(absFilePath));
    m_debounceTimer.StartOnce(kDebounceTimeout);
}

void GitChangesProvider::OnDebounceTimeout()
{
    auto paths = std::move(m_debouncePaths);
    m_debouncePaths.clear();
    for (const auto& path : paths) {
        RequestRefresh(path);
    }
}

void GitChangesProvider::RefreshAllOpenEditors()
{
    if (!m_plugin->IsShowChangeMarkers() || m_plugin->IsRemoteWorkspace()) {
        return;
    }
    for (auto* e : GetOpenEditors(m_plugin->GetManager())) {
        const wxString path = FileUtils::RealPath(e->GetFileName().GetFullPath());
        if (!path.empty()) {
            RequestRefresh(path);
        }
    }
}

void GitChangesProvider::ClearAll()
{
    BumpAllRevisionsAndClearQueue();

    // Clear the overlays of every open file. The revisions were bumped above, so in-flight
    // workers cannot re-paint them afterwards.
    for (auto* e : GetOpenEditors(m_plugin->GetManager())) {
        const wxString path = FileUtils::RealPath(e->GetFileName().GetFullPath());
        if (!path.empty()) {
            PostMarkersPayload(path, kEmptyPayload);
        }
    }
}

void GitChangesProvider::OnGitStateChanged()
{
    {
        std::lock_guard<std::mutex> lock(m_state->m_mutex);
        m_state->m_repoRootCache.clear();
    }
    RefreshAllOpenEditors();
}

void GitChangesProvider::ForgetFile(const wxString& absFilePath)
{
    const wxString path = FileUtils::RealPath(absFilePath);
    std::lock_guard<std::mutex> lock(m_state->m_mutex);
    m_state->m_revisions.erase(path);
}

void GitChangesProvider::BumpAllRevisionsAndClearQueue()
{
    std::lock_guard<std::mutex> lock(m_state->m_mutex);
    for (auto& pair : m_state->m_revisions) {
        ++pair.second;
    }
    m_state->m_queue.clear();
}

void GitChangesProvider::Enqueue(Request req)
{
    std::lock_guard<std::mutex> lock(m_state->m_mutex);
    // replace a pending request of the same file: only the newest buffer snapshot matters
    for (auto& pending : m_state->m_queue) {
        if (pending.m_path == req.m_path) {
            pending = std::move(req);
            m_state->m_cv.notify_one();
            return;
        }
    }
    m_state->m_queue.push_back(std::move(req));
    m_state->m_cv.notify_one();
}

void GitChangesProvider::WorkerLoop()
{
    while (true) {
        Request req;
        {
            std::unique_lock<std::mutex> lock(m_state->m_mutex);
            m_state->m_cv.wait(lock, [this]() { return m_state->m_cancel.load() || !m_state->m_queue.empty(); });
            if (m_state->m_cancel.load()) {
                return;
            }
            req = std::move(m_state->m_queue.front());
            m_state->m_queue.pop_front();
        }

        const wxString json = ComputeMarkers(req);
        if (m_state->m_cancel.load()) {
            return;
        }

        // Post the result back to the main thread. The state is captured by value so that
        // the callback stays safe even if the provider is gone by then.
        auto state = m_state;
        clPostToMain([state, path = req.m_path, revision = req.m_revision, json]() {
            bool accept = false;
            {
                std::lock_guard<std::mutex> lock(state->m_mutex);
                if (!state->m_cancel.load()) {
                    auto it = state->m_revisions.find(path);
                    accept = (it != state->m_revisions.end() && it->second == revision);
                }
            }
            if (accept) {
                PostMarkersPayload(path, json);
            }
        });
    }
}

wxString GitChangesProvider::ComputeMarkers(const Request& req) const
{
    if (m_state->m_cancel.load()) {
        return kEmptyPayload;
    }

    const wxString& git = req.m_gitExe;
    const wxString fileDir = wxFileName(req.m_path).GetPath();

    // Step 1: the repository root of **this file** (a file inside a submodule must diff
    // against the submodule's repository, not the plugin-wide one). Cached per directory,
    // the cache is cleared whenever the git state changes.
    wxString repoRoot;
    bool cacheHit = false;
    {
        std::lock_guard<std::mutex> lock(m_state->m_mutex);
        auto it = m_state->m_repoRootCache.find(fileDir);
        if (it != m_state->m_repoRootCache.end()) {
            repoRoot = it->second;
            cacheHit = true;
        }
    }
    if (!cacheHit) {
        GitOutput res;
        if (!RunGitSync(git, {"-C", fileDir, "rev-parse", "--show-toplevel"}, wxEmptyString, m_state->m_cancel, res) ||
            res.HasFatal() || res.out.empty()) {
            std::lock_guard<std::mutex> lock(m_state->m_mutex);
            m_state->m_repoRootCache[fileDir] = wxEmptyString;
            return kEmptyPayload;
        }
        repoRoot = DecodeRaw(res.out).BeforeFirst('\n');
        repoRoot.Trim(false).Trim(true);
        if (repoRoot.IsEmpty() || !wxFileName::DirExists(repoRoot)) {
            std::lock_guard<std::mutex> lock(m_state->m_mutex);
            m_state->m_repoRootCache[fileDir] = wxEmptyString;
            return kEmptyPayload;
        }
        std::lock_guard<std::mutex> lock(m_state->m_mutex);
        m_state->m_repoRootCache[fileDir] = repoRoot;
    }
    if (repoRoot.empty()) {
        return kEmptyPayload; // cached failure
    }

    // All later commands run with -C <repo-root>; <relpath> is relative to that root and
    // uses forward slashes
    const wxString relpath = RelativeToRoot(repoRoot, req.m_path);
    if (relpath.empty()) {
        return kEmptyPayload; // file is not inside the repository
    }

    // Step 2: file state. Plain --ignored: same result as --ignored=matching for an
    // explicit single-file pathspec, and no git version gate.
    GitOutput statusRes;
    if (!RunGitSync(git,
                    {"-C", repoRoot, "status", "-s", "--ignored", "--", relpath},
                    wxEmptyString,
                    m_state->m_cancel,
                    statusRes) ||
        statusRes.HasFatal()) {
        return kEmptyPayload;
    }

    bool allAdded = false;
    if (!statusRes.out.empty()) {
        const wxString entry = DecodeRaw(statusRes.out);
        if (entry.empty()) {
            return kEmptyPayload;
        }
        const wxChar firstCol = entry[0];
        switch (firstCol) {
        case '?': // untracked
            allAdded = true;
            break;
        case '!': // ignored
            return kEmptyPayload;
        case 'A': // staged add (including AM)
        case 'R': // rename  (approximation: the old path *is* in HEAD, accepted v1 behavior)
        case 'C': // copy
            allAdded = true;
            break;
        default:
            // tracked (or a worktree deletion, which the main-thread FileExists() check has
            // already turned into "empty") -> continue with the HEAD step below
            break;
        }
    }

    // Step 3: is the file in HEAD? (this is what removes the AM/R holes a status-letter-only
    // branch would leave; an unborn HEAD cannot reach this step)
    if (!allAdded) {
        GitOutput lsTree;
        if (!RunGitSync(git,
                        {"-C", repoRoot, "ls-tree", "HEAD", "--name-only", "--", relpath},
                        wxEmptyString,
                        m_state->m_cancel,
                        lsTree) ||
            lsTree.HasFatal()) {
            return kEmptyPayload;
        }
        if (lsTree.out.empty()) {
            // clean run, empty stdout: not in HEAD -> all lines are added
            allAdded = true;
        }
    }

    if (allAdded) {
        return AllAddedPayload(CountBufferLines(req.m_buffer));
    }

    // Step 4: fetch the raw HEAD blob. Empty stdout is legal here: ls-tree proved that the
    // file is in HEAD, so the HEAD file is simply empty and the diff yields all-added.
    GitOutput blob;
    if (!RunGitSync(
            git, {"-C", repoRoot, "cat-file", "blob", "HEAD:" + relpath}, wxEmptyString, m_state->m_cancel, blob) ||
        blob.HasFatal()) {
        // a fatal here after ls-tree succeeded is a real error: green markers would lie
        return kEmptyPayload;
    }

    // Binary files get no markers (cheap detection: a NUL byte in either side)
    if (RawContainsNul(blob.out) || req.m_buffer.find(wxUniChar(0)) != wxString::npos) {
        return kEmptyPayload;
    }

    wxString headText = DecodeRaw(blob.out);
    wxString bufferText = req.m_buffer;
    NormalizeForDiff(headText);
    NormalizeForDiff(bufferText);

    // Step 5: diff HEAD against the buffer. Identical inputs give an **empty** result
    // (clDTL early-returns on zero edit distance) -> post "empty" so listeners clear.
    clDTL dtl;
    dtl.DiffStrings(headText, bufferText, clDTL::kOnePane);
    const clDTL::LineInfoVec_t& result = dtl.GetResultLeft();
    if (result.empty()) {
        return kEmptyPayload;
    }

    std::vector<int> added, modified, deletedAfter;
    ClassifyDiff(result, added, modified, deletedAfter);
    if (added.empty() && modified.empty() && deletedAfter.empty()) {
        return kEmptyPayload;
    }
    return BuildMarkersJson(added, modified, deletedAfter);
}

void GitChangesProvider::PostMarkersPayload(const wxString& path, const wxString& json)
{
    clCommandEvent evt(wxEVT_GIT_FILE_CHANGES);
    evt.SetFileName(path);
    evt.SetString(json);
    EventNotifier::Get()->ProcessEvent(evt);
}
