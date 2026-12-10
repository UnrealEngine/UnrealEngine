// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "TraceStore.h"

/**
 * Live trace control over MessageBus (toolset trace-live), hosted in the daemon only: the daemon runs GEngineLoop.PreInit,
 * which MessageBus needs, while the single-process server's stdout is the protocol channel. Messaging, UdpMessaging and
 * SessionServices load on the first live tool call.
 *
 * The trace controller and the session manager are created on the main thread, which is attached as GameThread, so their
 * replies are queued to the GameThread: the server's pump loop runs them between requests, and a live tool pumps them
 * itself while it waits.
 */
namespace UE::InsightsMCP::LiveTrace
{
	/**
	 * Makes the live tools available; the daemon calls it once GEngineLoop.PreInit has run. Reads the kill switch,
	 * UNREAL_INSIGHTS_MCP_ENABLE_MESSAGING (off when "0", "false", "off" or "no", in any case), and
	 * UNREAL_INSIGHTS_MCP_ALLOW_REMOTE_RECORDING (on when "1", "true", "on" or "yes", in any case; off by default): whether
	 * trace_start's recorder takes a target on another computer. For one, the recorder listens on every interface and
	 * keeps the first connection, from whichever computer, so it is the user's choice. The setting is that of the
	 * environment the daemon starts in: the MCP configuration of the proxy that starts it.
	 */
	void EnableInDaemon();

	/**
	 * Whether a path is relative on this platform: on Windows without a drive and without a leading slash or backslash,
	 * elsewhere unless it starts with a slash.
	 */
	[[nodiscard]] bool IsRelativePath(const FString& Path);

	/** Why the live tools cannot run in this process (the single-process server, or switched off); empty when they can. */
	[[nodiscard]] FString GetUnavailableReason();

	/** trace_targets' arguments, as parsed. */
	struct FTargetsRequest
	{
		/** How long to wait for answers, in seconds; 0 lists the instances already known without asking again. */
		double WaitSeconds = 2.0;

		/** Lists only the instance with this id (digits with hyphens); empty lists every instance. */
		FString InstanceId;

		/** Lists only the instance of this process (from its instance name); 0 lists every instance. */
		int32 ProcessId = 0;
	};

	/**
	 * The trace service instances that answered on MessageBus within the last 30 s, with what their trace status and
	 * their session service report. Discovery and status requests go out about once a second while it waits, since the
	 * first ones in a fresh process are often lost; with a filter it returns as soon as the instance's session service,
	 * trace settings and channels have all answered.
	 *
	 * @return JSON: {wait_s, instances:[{instance_id, session_id, instance_name, pid, device, platform, instance_type,
	 *               build_date, changelist, current_level, play_has_begun, trace_system_status, is_tracing, is_paused,
	 *               endpoint, trace_guid, tail_size_bytes, enabled_channel_count, last_seen_s, recorder (while the
	 *               instance traces to this daemon's recorder, or that recorder still writes its file: {file, state,
	 *               bytes_received})}]}. pid and the session
	 *               fields are absent until the session service has answered, tail_size_bytes until the settings
	 *               have, and enabled_channel_count until the channels have.
	 */
	[[nodiscard]] FString Targets(const FTargetsRequest& Request, bool& bOutIsError);

	/**
	 * The full trace status of one instance, requested afresh: settings, presets, capabilities, channels and stats.
	 * A tool error when the instance does not answer within WaitSeconds.
	 */
	[[nodiscard]] FString TargetStatus(const FString& InstanceId, double WaitSeconds, bool& bOutIsError);

	/*
	 * The control tools. Each asks the instance for a fresh status first (up to WaitSeconds) and sends its command. Where
	 * a status can show the command's effect, it then waits up to WaitSeconds again for one that does, since the trace
	 * control messages have no replies of their own; Bookmark and Screenshot return once the command is sent. Each is a
	 * tool error when the instance does not answer, or does not confirm in time.
	 */

	/** Where trace_start sends the trace. */
	enum class EDestination : uint8
	{
		/** A file on the target's machine. */
		File,
		/** A trace server, at host[:port] as the target reaches it. */
		Host,
		/** The daemon's recorder (TraceRecorder.h): the target sends its trace here, and the daemon writes it to a local file. */
		Recorder,
	};

	/** trace_start's arguments, as parsed. */
	struct FStartRequest
	{
		FString InstanceId;
		EDestination Destination = EDestination::File;

		/**
		 * Destination File: the file's path on the target's machine (a relative one goes under its Profiling folder).
		 * Destination Recorder: the local file's path (a relative one goes under the Recordings folder of the daemon's
		 * state directory); empty for a name made of the time and the instance's name, in that folder.
		 */
		FString Path;

		/** Destination Host: host[:port] of the trace server. */
		FString Host;

		/**
		 * Channel and preset names to enable in addition to those already on. The runtime matches them: presets first,
		 * then channels in any case, with or without a trailing s or a "Channel" suffix.
		 */
		TArray<FString> Channels;

		/** Sends the target's tail (its recent history) first; otherwise the trace starts at the command. */
		bool bIncludeHistory = false;

		/**
		 * Destination File: overwrites an existing file. The runtime keeps this on once told (here, or by its
		 * -tracefiletrunc argument), so its later traces overwrite existing files too. Destination Recorder: overwrites an
		 * existing local file.
		 */
		bool bTruncate = false;

		double WaitSeconds = 5.0;
	};

	/**
	 * Starts a trace on an instance that is not tracing (the File or Send command), then waits for a status that shows it
	 * tracing to the destination requested, and for channel states that show the channels the start turns on. For the
	 * recorder, a recorder starts listening first, and the instance is told to send its trace to it: for a process on
	 * this computer, to 127.0.0.1, where alone the recorder listens; otherwise to this computer's address, the recorder
	 * listening on every interface. Whether the process runs here comes from its session service, which gets up to 3 s
	 * (within WaitSeconds) to answer.
	 *
	 * @return JSON: {instance_id, is_tracing, is_paused, destination, endpoint, trace_guid, include_history, recorder
	 *               (destination recorder: {file, listen_address, state, bytes_received}),
	 *               enabled_channels[], newly_enabled_channels[] (off before, on now); only when there are some:
	 *               unknown_channels[] (requested names, and members of requested presets, that are no channel),
	 *               read_only_channels[] (requested channels, and members of requested presets, that only the command
	 *               line sets), warning}. A tool error when the instance is already
	 *               tracing (with its endpoint), has trace compiled out, does not report the trace (naming the requested
	 *               channels it may have turned on), reports a trace that ends again within WaitSeconds, or traces to
	 *               another destination (another controller started first).
	 */
	[[nodiscard]] FString Start(const FStartRequest& Request, bool& bOutIsError);

	/** trace_stop's arguments, as parsed. */
	struct FStopRequest
	{
		FString InstanceId;

		/** Channels to turn off once the trace has stopped; nothing is turned off otherwise. */
		TArray<FString> DisableChannels;

		/**
		 * Set for auto_open: loads the trace file, returning trace_open's result (JSON), or false with its error. Used only
		 * for a file trace of an instance on this computer, or on a network path, once its size is steady; for a trace
		 * sent to an UnrealTraceServer on this computer, once its store has closed the trace's file (TraceStore.h); and for
		 * a recorder's file once the recorder has closed it.
		 */
		TFunction<bool(const FString& FilePath, FString& OutResult)> OpenTraceFile;

		/** With OpenTraceFile, for a trace sent to a trace server: the port its store answers on. */
		uint16 StorePort = TraceStorePort;

		double WaitSeconds = 5.0;
	};

	/**
	 * Stops the instance's trace, however it started (launch arguments, trace_start, a console command, Unreal Insights),
	 * then waits for a status that shows it not tracing, and for a recorder trace, for the recorder to close its file.
	 * The process keeps running. With OpenTraceFile, a trace sent to a trace server is looked up in the server's store
	 * (UnrealTraceServer's, at the endpoint's host, on StorePort) by its trace guid before the stop, since the store keeps
	 * the guid only while it receives the trace. A trace that has just started may not be listed yet, and its status may
	 * still give the guid of the trace before, so new lookups, each followed by a fresh status, start for up to 2 s; each
	 * store request and each status gets up to WaitSeconds, so a slow store or target makes the lookup longer. The stop
	 * names no trace, and a status after it gives none: a trace that replaces the instance's trace at the same endpoint
	 * (another controller stops it and starts one) while the store is asked is the one stopped and opened; one that
	 * replaces it after the last status, as the stop goes out, is stopped while the trace looked up is opened. After the
	 * stop, the call waits for the store to close the trace's file. A process that traces but reports no destination
	 * (one built before a TraceLog fix forgets it when it writes a snapshot) is stopped too, with a warning, and its
	 * trace is taken for this daemon's recorder's when that recorder still receives from it and its file opens with the
	 * trace's guid.
	 *
	 * @return JSON: {instance_id, stopped, destination (file, host, recorder for this daemon's recorder, secure, relay,
	 *               or unknown when the status names none), recorder (destination recorder: {file, state,
	 *               bytes_received, file_size, ended_by, error}), store (destination host with OpenTraceFile, once the
	 *               store has the trace: {address (host:port), on_this_computer, trace_id, file (a path on the store's
	 *               computer), receiving}),
	 *               endpoint (where the trace went),
	 *               on_this_computer (once the session service has answered), is_tracing; for a paused trace, was_paused
	 *               and a warning (the runtime forgets the paused channels at the stop, so they stay off); with
	 *               DisableChannels: disabled_channels[], unknown_channels[], read_only_channels[], disable_error; with
	 *               OpenTraceFile: opened (trace_open's result) or open_error}. A tool error when the instance is not
	 *               tracing, and when it stops tracing or traces elsewhere while the store is asked (nothing is stopped
	 *               then).
	 */
	[[nodiscard]] FString Stop(const FStopRequest& Request, bool& bOutIsError);

	/** Where trace_snapshot writes the snapshot. */
	enum class ESnapshotMode : uint8
	{
		/** TargetFile for a process on this computer, Store otherwise. */
		Auto,
		/** A file the process writes (SnapshotFile): a process on this computer only, since this server must find the file. */
		TargetFile,
		/** The trace server on this computer (SnapshotSend), started when none runs. */
		Store,
	};

	/** trace_snapshot's arguments, as parsed. */
	struct FSnapshotRequest
	{
		FString InstanceId;
		ESnapshotMode Mode = ESnapshotMode::Auto;

		/**
		 * TargetFile: the file's path on this computer (a relative one goes under the Recordings folder of the daemon's state
		 * directory); empty for a name made of the time and the instance's name, in that folder.
		 */
		FString Path;

		/** Store: the port the store on this computer answers on. */
		uint16 StorePort = TraceStorePort;

		/** Whether the request gave StorePort: an error when Auto picks TargetFile, as Path is when it picks Store. */
		bool bStorePortGiven = false;

		/** Set for auto_open: loads the snapshot's file, as FStopRequest's does. */
		TFunction<bool(const FString& FilePath, FString& OutResult)> OpenTraceFile;

		double WaitSeconds = 5.0;
	};

	/**
	 * Takes a snapshot of the instance: its tail (the recent history it keeps), which it writes in one go to a new trace,
	 * whether or not it traces, connecting no trace. The commands have no reply (protocol gap G9). For TargetFile the call
	 * waits for the file, or the file with the time the process adds to its name (-tracefiletimestamps), to appear and
	 * hold its size for a second; it sends no snapshot while either exists, under its name in any case, and none to a
	 * path that is not ASCII or too long for the runtime, which takes it as ASCII in 512 bytes. For Store it waits for a
	 * trace that the store did not hold before to come with the instance's session guid in its preamble, and be closed;
	 * traces of other processes are left aside. One is taken only once every other trace that came is known to be another
	 * process's, or when the wait ends: a trace whose preamble cannot be read (one the store gives as a relative path,
	 * from the trace server's folder, which this server does not know) holds it until then. The session guid tells the
	 * process, not the trace: a trace the process starts to the same store during the call is one of its new
	 * traces too. With the snapshot, that makes several (none opened); one the store still receives when the wait ends is
	 * reported with a warning that it may be either, and not opened; but one that another controller starts and stops
	 * during the call, before the snapshot reaches the store or when it fails, is taken for the snapshot (protocol gap G9:
	 * the snapshot commands have no reply). Processes that share a session guid (-tracesessionguid, or the same
	 * -SessionId) are one process to this: a trace another of them sends during the call counts as the instance's. A
	 * process that does not trace has a status without the session guid its traces open with, and its session id stands
	 * in for it: one started with -tracesessionguid then sends a snapshot that is not found, and the error gives the id
	 * of every trace with another session guid that came meanwhile. Neither mode tells a snapshot that the process
	 * stopped writing partway from a complete one. The snapshot of a store goes to port 1981, the only one SnapshotSend
	 * reaches: to 127.0.0.1 for a process on this computer, otherwise to this computer's address. Where the process runs
	 * comes from its session service, which gets up to 3 s (within WaitSeconds) to answer.
	 *
	 * @return JSON: {instance_id, mode (target_file or store), on_this_computer, file (the snapshot's file, on this
	 *               computer), size_bytes, settled (target_file: whether its size held), store (store: {address,
	 *               on_this_computer, trace_id, file, receiving}), trace_server_started (store), new_store_traces[] (store,
	 *               when several traces came: the snapshot is one of them), warning (then, when the file or the store's
	 *               trace was not complete yet, or when the instance traced and a status asked for after the snapshot
	 *               shows that it forgot where its trace goes, as processes built before a TraceLog fix do); with
	 *               OpenTraceFile: opened or open_error}. A tool error when the instance keeps no tail, has trace compiled
	 *               out, runs elsewhere for TargetFile, writes no file or sends no trace within WaitSeconds, when the store
	 *               cannot be asked, and when Auto picks a mode that the request's Path or StorePort does not go with.
	 */
	[[nodiscard]] FString Snapshot(const FSnapshotRequest& Request, bool& bOutIsError);

	/** A channel name as the trace controller matches it (HashName in TraceControllerCommands.cpp): upper case, without a trailing lowercase s. */
	[[nodiscard]] FString ControllerChannelKey(const FString& Name);

	/** trace_channels' arguments, as parsed. */
	struct FChannelsRequest
	{
		FString InstanceId;

		/**
		 * Channel or preset names to enable; channel names to disable. The controller matches them: in any case, without
		 * a trailing lowercase s.
		 */
		TArray<FString> Enable;
		TArray<FString> Disable;

		double WaitSeconds = 5.0;
	};

	/**
	 * Enables and disables channels by name, presets in Enable expanded. Unknown and read-only names are reported, not
	 * sent: the controller would drop them silently.
	 *
	 * @return JSON: {instance_id, channels:[{name, enabled}] (the channels sent), enabled_channel_count,
	 *               unknown_channels[], read_only_channels[] (only when there are some)}.
	 */
	[[nodiscard]] FString SetChannels(const FChannelsRequest& Request, bool& bOutIsError);

	/**
	 * Pauses (mutes every channel that is not read-only) or resumes the instance's tracing. Nothing is sent when it is
	 * already in that state: a second pause would replace the channels that resume restores. Pausing a process that is
	 * not tracing is a tool error, also when it is paused already, since its muted channels would be missing from its
	 * next trace; resuming one is not, since a trace that ended without a stop (a dropped connection) leaves the process
	 * paused. Pausing a process with no channel on is a tool error too: the runtime would not report itself paused.
	 *
	 * @return JSON: {instance_id, is_paused, is_tracing, changed}.
	 */
	[[nodiscard]] FString PauseOrResume(const FString& InstanceId, bool bPause, double WaitSeconds, bool& bOutIsError);

	/**
	 * Sends a bookmark, or a screenshot request. No status shows either, so these return once the command is sent, with
	 * a warning when the channel that records it is off or missing.
	 *
	 * @return JSON: {instance_id, sent, is_tracing, warning (only when there is one)}.
	 */
	[[nodiscard]] FString Bookmark(const FString& InstanceId, const FString& Label, double WaitSeconds, bool& bOutIsError);
	[[nodiscard]] FString Screenshot(const FString& InstanceId, const FString& Name, bool bShowUI, double WaitSeconds, bool& bOutIsError);

	/**
	 * Stops the recorder traces first, so that their files are complete: their instances get a stop, and the streams get
	 * a few seconds to end. Then releases the trace controller and the session manager; must run before
	 * FEngineLoop::AppPreExit.
	 */
	void Shutdown();

} // namespace UE::InsightsMCP::LiveTrace
