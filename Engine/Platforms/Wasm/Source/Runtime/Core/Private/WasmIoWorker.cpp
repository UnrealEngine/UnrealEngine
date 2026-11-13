// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmIoWorker.h"
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdio>

// Runs on the browser main thread: makes the IO worker from its own source and hands it the memory and a channel name of this
// page's (a BroadcastChannel reaches every same-origin page). The worker sets *Ready to 1 once it listens. Returns the
// channel's number, 0 if the worker could not be made
EM_JS(int, WasmIoWorker_Create, (double Ready), {
	function IoWorkerMain() {
		var Memory = null;
		var Utf8 = function(Address) {
			var Bytes = new Uint8Array(Memory.buffer);
			var End = Address;
			while (Bytes[End]) ++End;
			// TextDecoder takes no view of shared memory
			return new TextDecoder().decode(Bytes.slice(Address, End));
		};
		// A whole number from a header, NaN for anything else (no regex escapes: EM_JS bodies are C string literals)
		var Whole = function(Text) { return /^[0-9]+$/.test(Text) ? parseInt(Text, 10) : NaN; };
		// Whether a Content-Range is "bytes <First>-<Last>/<total>" with the file's size as total when this worker knows it
		// (RFC 9110: the unit is case-insensitive, the positions are decimal numbers, leading zeroes allowed)
		var RangeMatches = function(Value, Url, First, Last) {
			var Parts = /^bytes +([0-9]+)-([0-9]+)[/]([0-9]+|[*])$/i.exec(Value.trim());
			if (!Parts || Whole(Parts[1]) !== First || Whole(Parts[2]) !== Last) return false;
			var Known = Files[Url] ? Files[Url].Size : undefined;
			return Parts[3] === "*" || (Whole(Parts[3]) > Last && (Known === undefined || Whole(Parts[3]) === Known));
		};
		// An un-ranged answer's first Keep bytes and the length of its whole (decoded) body, read as a stream: the rest is counted,
		// not held, so a large file's whole answer never sits in memory (a host that refuses a file's first range)
		var ReadHead = async function(Response, Keep) {
			var Head = new Uint8Array(Keep), Have = 0, Total = 0;
			if (!Response.body) return { Head: Head.subarray(0, 0), Total: 0 };
			var Reader = Response.body.getReader();
			for (;;) {
				var Part = await Reader.read();
				if (Part.done) break;
				if (Have < Keep) {
					var Take = Math.min(Keep - Have, Part.value.byteLength);
					Head.set(Part.value.subarray(0, Take), Have);
					Have += Take;
				}
				Total += Part.value.byteLength;
			}
			return { Head: Head.slice(0, Have), Total: Total };
		};
		// An un-ranged answer's bytes [Begin, End) and the length of its whole (decoded) body, read as a stream like ReadHead
		var ReadSpan = async function(Response, Begin, End) {
			var Span = new Uint8Array(Math.max(0, End - Begin)), At = 0;
			if (!Response.body) return { Span: Span.subarray(0, 0), Total: 0 };
			var Reader = Response.body.getReader();
			for (;;) {
				var Part = await Reader.read();
				if (Part.done) break;
				var From = Math.max(Begin, At), To = Math.min(End, At + Part.value.byteLength);
				if (To > From) Span.set(Part.value.subarray(From - At, To - At), From - Begin);
				At += Part.value.byteLength;
			}
			return { Span: Span, Total: At };
		};
		// A file read whole from a host that refuses ranges is kept whole up to this size, else only the chunks asked for
		var NoRangesKeepAll = 64 * 1024 * 1024;
		// GenericPlatformIoDispatcher.cpp's FRange {Url, Offset, Size, FirstDest, NumDests} and FDest {Address, Size}, as doubles
		var FetchRanges = function(Request) {
			var Spec = new Float64Array(Memory.buffer, Request.Ranges, Request.NumRanges * 5).slice();
			var Left = Request.NumRanges;
			var Settle = function(Index, bOk) {
				new Int32Array(Memory.buffer, Request.Results, Request.NumRanges)[Index] = bOk ? 1 : -1;
				if (--Left === 0) {
					var Flag = new Int32Array(Memory.buffer, Request.State, 1);
					Atomics.store(Flag, 0, 1);
					Atomics.notify(Flag, 0);
				}
			};
			var Start = function(Index) {
				var Url = Utf8(Spec[Index * 5]);
				var Offset = Spec[Index * 5 + 1], Size = Spec[Index * 5 + 2], First = Spec[Index * 5 + 3], Count = Spec[Index * 5 + 4];
				fetch(Url, { headers: { "Range": "bytes=" + Offset + "-" + (Offset + Size - 1) } }).then(function(Response) {
					if (Response.status !== 206) {
						if (Response.body) Response.body.cancel();
						throw new Error("status " + Response.status);
					}
					// A host answering another range of the same length would feed IoStore the wrong bytes: a readable Content-Range
					// must be the range asked for. An unreadable one (another origin without Access-Control-Expose-Headers) passes
					var Answered = Response.headers.get("Content-Range");
					if (Answered !== null && !RangeMatches(Answered, Url, Offset, Offset + Size - 1)) {
						if (Response.body) Response.body.cancel();
						console.error("LogIoDispatcher: Error: range read " + Url + " asked bytes " + Offset + "-" + (Offset + Size - 1) + ", the host answered " + Answered);
						throw new Error("Content-Range " + Answered);
					}
					return Response.arrayBuffer();
				}).then(function(Data) {
					if (Data.byteLength !== Size) throw new Error("got " + Data.byteLength + " of " + Size + " bytes");
					if (Atomics.load(new Int32Array(Memory.buffer, Request.Generation, 1), 0) !== Request.Expected) return Settle(Index, false);
					var Targets = new Float64Array(Memory.buffer, Request.Dests, (First + Count) * 2);
					var Heap = new Uint8Array(Memory.buffer);
					var At = 0;
					for (var Dest = First; Dest < First + Count; ++Dest) {
						var DestSize = Targets[Dest * 2 + 1];
						Heap.set(new Uint8Array(Data, At, DestSize), Targets[Dest * 2]);
						At += DestSize;
					}
					Settle(Index, true);
				}).catch(function(Failure) {
					console.warn("LogIoDispatcher: range read " + Url + " " + Offset + "+" + Size + " failed (" + Failure + "); read from the file");
					Settle(Index, false);
				});
			};
			for (var Index = 0; Index < Request.NumRanges; ++Index) Start(Index);
		};

		// WasmFetchBackend.cpp's files: each URL's chunks, cached here for the page's life (Build/Link/wasmfs_fetch.js, which
		// the WasmFS fetch backend's proxy thread ran, keeps its changes 1-4 here)
		var Files = {};   // URL -> {Size, Chunks, ChunkSize}, or the promise of it while its first fetch runs
		var Sizes = {};   // URL -> the file's size in the page's file list (wasm-manifest.json "size"), sent with the memory
		var Fail = function(Status) { return { Status: Status }; };
		// The listed size of a file, NaN when the list has none. WasmFS joins raw names to its base URL, the list holds URL.href
		var ListedSize = function(Url) {
			var Size = Sizes[Url];
			if (Size === undefined) {
				try { Size = Sizes[new URL(Url).href]; } catch (Failure) {}
			}
			return Size >= 0 ? Size : NaN;
		};
		// The total size of a 206's "bytes <Start>-<end>/<total>", NaN when it does not start at Start or gives no total (the
		// unit is case-insensitive and the positions may have leading zeroes, as in RangeMatches)
		var ContentRange = function(Response, Start) {
			var Parts = /^bytes +([0-9]+)-([0-9]+)[/]([0-9]+)$/i.exec((Response.headers.get("Content-Range") || "").trim());
			return (Parts && Whole(Parts[1]) === Start) ? Whole(Parts[3]) : NaN;
		};
		// The first access: one ranged GET of the first two chunks; of an IoStore container only its first byte, for its size
		var FirstFetch = async function(Url, ChunkSize) {
			var SizeOnly = Url.split(/[?#]/)[0].toLowerCase().endsWith(".ucas");
			var Asked = "bytes=0-" + (SizeOnly ? 0 : ChunkSize * 2 - 1);
			var First = await fetch(Url, { headers: { "Range": Asked } });
			var Size = NaN, Data, Total, bNoRanges = false;
			if (First.status === 416) {
				// A range past the end gets the bytes up to it (RFC 9110); a host that refuses it instead still says the size
				// ("bytes */<size>"): the file is empty only when that is 0, else its bytes are fetched again with a range inside
				// it. A 416 without a readable size (or one the range fitted in) is fetched once more without the range
				var Refused = First.headers.get("Content-Range");
				// The size counts the representation's bytes, so it is the file's only without a content coding
				var Coded = First.headers.get("Content-Encoding");
				var bIdentity = Coded === null || Coded.trim().toLowerCase() === "identity";
				if (bIdentity && Refused !== null && Refused.trim().toLowerCase().indexOf("bytes */") === 0) Size = Whole(Refused.trim().slice(8));
				if (First.body) First.body.cancel();
				if (Size === 0) return { Size: 0, Chunks: [new Uint8Array(0)], ChunkSize: 1 };
				// bytes=0-0 lies inside any file that isn't empty, so a host refusing it refuses ranges: read the container whole
				if (Size > 0 && SizeOnly) return { Size: Size, Chunks: [], ChunkSize: ChunkSize, NoRanges: true };
				var Again = Size > 0 && Size < ChunkSize * 2 ? "bytes=0-" + (Size - 1) : "";
				First = await fetch(Url, Again ? { headers: { "Range": Again } } : {});
				if (Again && First.status === 200) {
					// the host ignored the range inside the file: that is the whole file
					Again = "";
				} else if (Again && First.status !== 206) {
					// the host refuses even a range inside the file: fetch the whole file
					if (First.body) First.body.cancel();
					console.warn("WasmFS fetch: " + Url + " refused bytes=0-" + (Size - 1) + " (status " + First.status + "); reading the whole file");
					Again = "";
					First = await fetch(Url, {});
				}
				// the ranged refetch must be a 206, the whole-file one a 200 (not a cached partial answer)
				if (Again ? First.status !== 206 : First.status !== 200) {
					if (First.body) First.body.cancel();
					console.error("WasmFS fetch: " + Url + " asked " + Asked + ", got status 416 (Content-Range " + Refused + "), then status " + First.status + " for " + (Again || "the whole file"));
					throw Fail(First.status === 404 ? 404 : 0);
				}
				// The whole-file answer is read as a stream: its first two chunks kept (none for an IoStore container, which only
				// needs its size), the rest counted, so its size is the decoded body's whatever its encoding
				if (!Again) {
					// An IoStore container needs only its size: a same-origin answer (every header readable) without a
					// Content-Encoding says it in Content-Length, so its body is not downloaded
					var Length = Whole(First.headers.get("Content-Length") || "");
					if (SizeOnly && First.type === "basic" && First.headers.get("Content-Encoding") === null && !isNaN(Length)) {
						if (First.body) First.body.cancel();
						return { Size: Length, Chunks: Length === 0 ? [new Uint8Array(0)] : [], ChunkSize: Length === 0 ? 1 : ChunkSize, NoRanges: true };
					}
					var Counted = await ReadHead(First, SizeOnly ? 0 : ChunkSize * 2);
					if (SizeOnly) return { Size: Counted.Total, Chunks: Counted.Total === 0 ? [new Uint8Array(0)] : [], ChunkSize: Counted.Total === 0 ? 1 : ChunkSize, NoRanges: true };
					Data = Counted.Head;
					Total = Counted.Total;
					// The host refused the file's first range, so later reads of it ask for the whole file (FetchChunks)
					bNoRanges = true;
				}
			}
			if (!First.ok) throw Fail(First.status);
			if (Data === undefined) {
				Data = new Uint8Array(await First.arrayBuffer());
				Total = First.status === 206 ? ContentRange(First, 0) : Data.byteLength;
			}
			// A 206 from another origin that does not expose Content-Range (Access-Control-Expose-Headers) has none to read: the
			// size is the page's file list's (every file the engine mounts is listed). A file the list lacks fails the read, as
			// before: a short body cannot tell the file's end from a range a host or proxy cut short
			if (First.status === 206 && First.headers.get("Content-Range") === null && !(Size > 0)) {
				var Listed = ListedSize(Url);
				Total = Listed >= Data.byteLength ? Listed : NaN;
				if (isNaN(Total)) {
					console.error("WasmFS fetch: " + Url + " asked " + Asked + ", got " + Data.byteLength + " bytes, no readable Content-Range and " + (isNaN(Listed) ? "no listed size" : "listed size " + Listed));
					throw Fail(0);
				}
			}
			// after a 416 that gave the size, the answer must be that file: its total, and no more bytes than it
			if (isNaN(Total) || (Size > 0 && (Total !== Size || Data.byteLength > Size))) {
				console.error("WasmFS fetch: " + Url + " asked bytes 0-" + (ChunkSize * 2 - 1) + ", got " + First.headers.get("Content-Range") + (Size > 0 ? " after a 416 giving size " + Size : ""));
				throw Fail(0);
			}
			if (Total <= Data.byteLength) return { Size: Data.byteLength, Chunks: [Data], ChunkSize: Math.max(1, Data.byteLength) };
			if (SizeOnly) return { Size: Total, Chunks: [], ChunkSize: ChunkSize };
			// A short 206 keeps only the whole chunks it carries: a partial chunk marked present would read as the file's bytes
			var Expected = Math.min(ChunkSize * 2, Total);
			if (Data.byteLength < Expected && Data.byteLength < ChunkSize) {
				console.error("WasmFS fetch: " + Url + " asked bytes 0-" + (Expected - 1) + ", got " + Data.byteLength + " bytes");
				throw Fail(0);
			}
			var Chunks = [Data.slice(0, ChunkSize)];
			if (Data.byteLength >= Expected) Chunks.push(Data.slice(ChunkSize, Expected));
			return { Size: Total, Chunks: Chunks, ChunkSize: ChunkSize, NoRanges: bNoRanges };
		};
		var FileInfo = function(Url, ChunkSize) {
			if (!Files[Url]) {
				Files[Url] = FirstFetch(Url, ChunkSize).then(function(Info) { Files[Url] = Info; return Info; },
					function(Failure) { delete Files[Url]; throw Failure; });
			}
			return Promise.resolve(Files[Url]);
		};
		// Fetches the chunks covering [Offset, Offset + Length) that are not cached yet, in one request
		var FetchChunks = async function(Url, Info, Offset, Length) {
			Length = Math.min(Length, Info.Size - Offset);
			if (Length <= 0) return;
			var ChunkSize = Info.ChunkSize;
			var FirstChunk = Math.floor(Offset / ChunkSize), LastChunk = Math.floor((Offset + Length - 1) / ChunkSize);
			var Missing = false;
			for (var Chunk = FirstChunk; Chunk <= LastChunk && !Missing; ++Chunk) Missing = !Info.Chunks[Chunk];
			if (!Missing) return;
			var Start = FirstChunk * ChunkSize, End = Math.min((LastChunk + 1) * ChunkSize, Info.Size);
			if (Info.NoRanges) {
				// A host that refuses ranges sends the whole file each time, read as a stream. A small file is kept whole, so it is
				// fetched once (one fetch shared by the reads that wait for it); a large one (an IoStore container) keeps only the
				// chunks asked for, so the whole file never sits in memory
				var bKeepAll = Info.Size <= NoRangesKeepAll;
				if (bKeepAll && Info.WholeFetch) {
					await Info.WholeFetch;
					return FetchChunks(Url, Info, Offset, Length);
				}
				var Work = (async function() {
					var Whole200 = await fetch(Url);
					if (Whole200.status !== 200) {
						if (Whole200.body) Whole200.body.cancel();
						console.error("WasmFS fetch: " + Url + " (a host that refuses ranges) got status " + Whole200.status + " for the whole file");
						throw Fail(Whole200.status === 404 ? 404 : 0);
					}
					var Keep = bKeepAll ? [0, Info.Size] : [Start, End];
					var Got = await ReadSpan(Whole200, Keep[0], Keep[1]);
					if (Got.Total !== Info.Size) {
						console.error("WasmFS fetch: " + Url + " whole file is " + Got.Total + " bytes, expected " + Info.Size);
						throw Fail(0);
					}
					for (var Each = Math.floor(Keep[0] / ChunkSize); Each * ChunkSize < Keep[1]; ++Each) {
						if (!Info.Chunks[Each]) Info.Chunks[Each] = Got.Span.slice(Each * ChunkSize - Keep[0], Math.min((Each + 1) * ChunkSize, Info.Size) - Keep[0]);
					}
				})();
				if (bKeepAll) {
					Info.WholeFetch = Work;
					try { await Work; } finally { Info.WholeFetch = null; }
				} else {
					await Work;
				}
				return;
			}
			var Response = await fetch(Url, { headers: { "Range": "bytes=" + Start + "-" + (End - 1) } });
			if (!Response.ok) throw Fail(Response.status);
			var Bytes = new Uint8Array(await Response.arrayBuffer());
			// Only a 206 starting at Start and covering the range is sliced; a 200 of the whole file is cut to it; else an error.
			// A 206 whose Content-Range another origin hides passes with exactly the range's length, as IoStore's range reads take it
			var bPartial = Response.status === 206;
			var bHidden = bPartial && Response.headers.get("Content-Range") === null;
			if (bPartial ? (bHidden ? Bytes.byteLength !== End - Start : (isNaN(ContentRange(Response, Start)) || Bytes.byteLength < End - Start)) : !(Response.status === 200 && Bytes.byteLength === Info.Size)) {
				console.error("WasmFS fetch: " + Url + " asked bytes " + Start + "-" + (End - 1) + ", got status " + Response.status + " " + Response.headers.get("Content-Range") + " (" + Bytes.byteLength + " bytes)");
				throw Fail(0);
			}
			if (!bPartial) Bytes = Bytes.subarray(Start, End);
			for (Chunk = FirstChunk; Chunk <= LastChunk; ++Chunk) {
				Info.Chunks[Chunk] = Bytes.slice(Chunk * ChunkSize - Start, (Chunk + 1) * ChunkSize - Start);
			}
		};
		// A file request's answer: Result (a double) at Reply, then the flag after it set to 1 and woken
		var Answer = function(Reply, Result) {
			new Float64Array(Memory.buffer, Reply, 1)[0] = Result;
			var Flag = new Int32Array(Memory.buffer, Reply + 8, 1);
			Atomics.store(Flag, 0, 1);
			Atomics.notify(Flag, 0);
		};
		// Bytes read, or -1 (the file is missing) or -2 (any other failure)
		var ReadFile = async function(Request) {
			try {
				var Info = await FileInfo(Request.Url, Request.ChunkSize);
				await FetchChunks(Request.Url, Info, Request.Offset, Request.Length);
				var Length = Math.min(Request.Length, Info.Size - Request.Offset);
				var Heap = new Uint8Array(Memory.buffer);
				var ChunkSize = Info.ChunkSize;
				for (var Chunk = Math.floor(Request.Offset / ChunkSize); Length > 0 && Chunk * ChunkSize < Request.Offset + Length; ++Chunk) {
					var ChunkStart = Chunk * ChunkSize;
					var Start = Math.max(ChunkStart, Request.Offset), End = Math.min(ChunkStart + ChunkSize, Request.Offset + Length);
					Heap.set(Info.Chunks[Chunk].subarray(Start - ChunkStart, End - ChunkStart), Request.Dest + (Start - Request.Offset));
				}
				Answer(Request.Reply, Math.max(0, Length));
			} catch (Failure) {
				Answer(Request.Reply, Failure && Failure.Status === 404 ? -1 : -2);
			}
		};
		var FileSize = async function(Request) {
			try {
				Answer(Request.Reply, (await FileInfo(Request.Url, Request.ChunkSize)).Size);
			} catch (Failure) {
				Answer(Request.Reply, -2);
			}
		};

		onmessage = function(Init) {
			Memory = Init.data.Memory;
			Sizes = Init.data.Sizes || {};
			var Channel = new BroadcastChannel(Init.data.Channel);
			Channel.onmessage = function(Event) {
				if (Event.data.Kind === "ranges") FetchRanges(Event.data);
				else if (Event.data.Kind === "read") ReadFile(Event.data);
				else if (Event.data.Kind === "size") FileSize(Event.data);
			};
			var Flag = new Int32Array(Memory.buffer, Init.data.Ready, 1);
			Atomics.store(Flag, 0, 1);
			Atomics.notify(Flag, 0);
		};
	}
	if (typeof wasmMemory === "undefined" || typeof Worker === "undefined" || typeof BroadcastChannel === "undefined") {
		return 0;
	}
	try {
		var ChannelNumber = 1 + Math.floor(Math.random() * 0x7ffffffe);
		var Source = "(" + IoWorkerMain.toString() + ")();";
		var IoWorker = new Worker(URL.createObjectURL(new Blob([Source], { type: "text/javascript" })), { name: "ue-io" });
		// Each listed file's size by its URL (as WasmStartup.cpp mounts it), for a host whose ranges hide their total size
		var Sizes = {};
		var Entries = (typeof Module !== "undefined" && Module["wasmManifest"]) ? Module["wasmManifest"] : [];
		for (var Index = 0; Index < Entries.length; ++Index) {
			var Entry = Entries[Index];
			if (Entry && Entry.url && typeof Entry.size === "number" && Entry.size >= 0) {
				try { Sizes[new URL(Entry.url, location.href).href] = Entry.size; } catch (Failure) {}
			}
		}
		IoWorker.postMessage({ Memory: wasmMemory, Channel: "ue-io-" + ChannelNumber, Ready: Ready, Sizes: Sizes });
		Module["ueIoWorker"] = IoWorker;
		return ChannelNumber;
	} catch (Failure) {
		console.warn("LogWasm: the IO worker could not start (" + Failure + ")");
		return 0;
	}
});

// Posts a request to the IO worker from the calling thread, through its own BroadcastChannel to the worker's
EM_JS(void, WasmIoWorker_PostRanges, (int Channel, double Ranges, int NumRanges, double Dests, double Results, double State, double Generation, int Expected), {
	var Name = "ue-io-" + Channel;
	if (!globalThis.ueIoChannel || globalThis.ueIoChannel.name !== Name) {
		globalThis.ueIoChannel = new BroadcastChannel(Name);
	}
	globalThis.ueIoChannel.postMessage({ Kind: "ranges", Ranges: Ranges, NumRanges: NumRanges, Dests: Dests, Results: Results,
		State: State, Generation: Generation, Expected: Expected });
});

// A file request ("read" with Dest and Length, or "size"), answered at Reply. Addresses are doubles, as on wasm32 and wasm64
EM_JS(void, WasmIoWorker_PostFile, (int Channel, int bRead, double Url, int ChunkSize, double Offset, double Length, double Dest, double Reply), {
	var Name = "ue-io-" + Channel;
	if (!globalThis.ueIoChannel || globalThis.ueIoChannel.name !== Name) {
		globalThis.ueIoChannel = new BroadcastChannel(Name);
	}
	globalThis.ueIoChannel.postMessage({ Kind: bRead ? "read" : "size", Url: UTF8ToString(Url), ChunkSize: ChunkSize, Offset: Offset,
		Length: Length, Dest: Dest, Reply: Reply });
});

namespace UE::WasmIoWorker
{
	namespace
	{
		std::atomic<int32> GReady{0};
		int32 GChannel = 0;

		void CreateOnMainThread(void* Arg)
		{
			*static_cast<int32*>(Arg) = WasmIoWorker_Create(double(UPTRINT(&GReady)));
		}
	}

	bool Start()
	{
		static const bool bStarted = []()
		{
			int32 Channel = 0;
			if (emscripten_is_main_browser_thread()
				|| !emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), &CreateOnMainThread, &Channel)
				|| Channel == 0)
			{
				return false;
			}
			// The worker loads its script and opens its channel asynchronously; a post before that would be lost
			for (int32 Waited = 0; GReady.load() == 0; ++Waited)
			{
				if (Waited >= 10)
				{
					printf("LogWasm: Warning: the IO worker had not started after 10 s\n");
					return false;
				}
				emscripten_futex_wait(&GReady, 0, 1000.0);
			}
			GChannel = Channel;
			return true;
		}();
		return bStarted;
	}

	bool FetchRanges(const void* Ranges, int32 NumRanges, const void* Dests, int32* Results, int32* State, const int32* Generation, int32 Expected)
	{
		if (!Start())
		{
			return false;
		}
		WasmIoWorker_PostRanges(GChannel, double(UPTRINT(Ranges)), NumRanges, double(UPTRINT(Dests)), double(UPTRINT(Results)),
			double(UPTRINT(State)), double(UPTRINT(Generation)), Expected);
		return true;
	}

	namespace
	{
		/** A file request's answer, written by the worker: Result, then Flag (at byte 8) set to 1 */
		struct alignas(8) FReply
		{
			double Result = 0.0;
			std::atomic<int32> Flag{0};
		};
		static_assert(offsetof(FReply, Flag) == 8, "the IO worker writes the flag at Reply + 8");

		double RequestFile(bool bRead, const char* Url, uint32 ChunkSize, uint64 Offset, uint64 Length, uint8* Dest)
		{
			FReply Reply;
			WasmIoWorker_PostFile(GChannel, bRead, double(UPTRINT(Url)), int32(ChunkSize), double(Offset), double(Length), double(UPTRINT(Dest)), double(UPTRINT(&Reply)));
			// No time limit, like the WasmFS proxy thread this replaces: a read has nowhere else to come from
			while (Reply.Flag.load() == 0)
			{
				emscripten_futex_wait(&Reply.Flag, 0, 1000.0);
			}
			return Reply.Result;
		}
	}

	int64 ReadFile(const char* Url, uint32 ChunkSize, uint64 Offset, uint64 Length, uint8* Dest)
	{
		if (!Start())
		{
			return -EBADF;
		}
		const double Result = RequestFile(true, Url, ChunkSize, Offset, Length, Dest);
		return Result == -1.0 ? -ENOENT : Result < 0.0 ? -EBADF : int64(Result);
	}

	int64 FileSize(const char* Url, uint32 ChunkSize)
	{
		if (!Start())
		{
			return 0;
		}
		const double Result = RequestFile(false, Url, ChunkSize, 0, 0, nullptr);
		return Result > 0.0 ? int64(Result) : 0;
	}
}
