//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//
// copyright            : (C) 2026 by CodeLite contributors
// file name            : GitChangesProvider.h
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

#include "git_change_marker.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <wx/string.h>
#include <wx/timer.h>
#include <wx/wx.h>

class GitPlugin;

/**
 * @brief Computes, for the files open in the editor, which lines differ from their HEAD
 * revision, and posts wxEVT_GIT_FILE_CHANGES events with the result.
 *
 * Owned by GitPlugin (which forwards the editor events to it). All public methods must be
 * called from the main thread. The git commands and the diff itself run on a single worker
 * thread with a request queue (one spawn storm at startup is enough), and the result is
 * posted back to the main thread with clPostToMain.
 *
 * Stale-result rule: every request carries the per-file revision number it was created
 * with; the result is dropped on delivery when the file's current revision differs.
 *
 * Shutdown rule: the destructor sets the shared cancel flag (checked by the worker and
 * inside the process-read loop, where it terminates the running git process) and joins the
 * worker thread, so nothing posts to EventNotifier during/after app teardown.
 */
class GitChangesProvider
{
public:
    explicit GitChangesProvider(GitPlugin* plugin);
    ~GitChangesProvider();

    /**
     * @brief start a refresh for the given file (main thread)
     * @param absFilePath absolute file path (it gets normalized with FileUtils::RealPath)
     */
    void RequestRefresh(const wxString& absFilePath);

    /**
     * @brief like RequestRefresh, but coalesced through a 500ms debounce timer (typing)
     */
    void ScheduleRefresh(const wxString& absFilePath);

    /// Refresh all files currently open in the editor (startup, setting turned on)
    void RefreshAllOpenEditors();

    /// The markers setting was turned off: invalidate all in-flight results and post an
    /// "empty" payload for every open file so the overlays clear
    void ClearAll();

    /// Git state changed (status re-queued, commit, ...): reset the repo-root cache and
    /// refresh all open editors
    void OnGitStateChanged();

    /// A file was closed: forget its revision counter
    void ForgetFile(const wxString& absFilePath);

    wxDECLARE_NO_COPY_CLASS(GitChangesProvider);

private:
    struct Request {
        wxString m_path;   ///< RealPath-normalized absolute path
        size_t m_revision; ///< per-file revision this request was created with
        wxString m_buffer; ///< snapshot of the editor buffer text
        wxString m_gitExe; ///< git executable path (resolved on the main thread)
    };

    /// State shared between the main thread and the worker thread. It outlives the provider
    /// if a clPostToMain callback still holds a reference to it.
    struct SharedState {
        std::mutex m_mutex;
        std::condition_variable m_cv;
        std::deque<Request> m_queue;
        /// per-file revision counter (guarded by m_mutex)
        std::unordered_map<wxString, size_t> m_revisions;
        /// per-directory repo root cache (worker thread only, guarded by m_mutex)
        std::unordered_map<wxString, wxString> m_repoRootCache;
        std::atomic<bool> m_cancel{false};
    };

    void WorkerLoop();

    /// Runs a single request on the worker thread, returns the JSON payload
    wxString ComputeMarkers(const Request& req) const;

    /// Enqueue a request, replacing a not-yet-processed request of the same file
    void Enqueue(Request req);

    /// Post the given JSON payload for the given file (main thread, synchronous)
    static void PostMarkersPayload(const wxString& path, const wxString& json);

    void BumpAllRevisionsAndClearQueue();
    void OnDebounceTimeout();

    GitPlugin* m_plugin = nullptr;
    std::shared_ptr<SharedState> m_state;
    std::thread m_worker;

    /// Debounce (main thread): files waiting for a refresh + the timer
    wxEvtHandler m_debounceHandler;
    wxTimer m_debounceTimer;
    std::unordered_set<wxString> m_debouncePaths;
};
