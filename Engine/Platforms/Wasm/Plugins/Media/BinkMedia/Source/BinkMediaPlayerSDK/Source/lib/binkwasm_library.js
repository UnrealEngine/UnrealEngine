// binkwasm_library.js - the host services libBink*Wasm.a imports, implemented on top of Emscripten.
//
// Add it to your emcc link line:   emcc ... libBink2Wasm.a --js-library binkwasm_library.js
//
// Files go through Emscripten's FS (so --preload-file / --embed-file / FS.writeFile all work), the timer is
// emscripten_get_now, and audio is a Web Audio ScriptProcessorNode pulling from Bink's ring buffer through
// the three bink_wasm_audio_* exports.  Keep this in step with binkwasm_host.h and binkwasm.js.
//
// The same file serves libBink*Wasm64.a (-sMEMORY64): the __sig of each function tells Emscripten which
// parameters are pointers, so they arrive here as Numbers in both builds.
//
// Programs linked with -pthread (and -sPROXY_TO_PTHREAD, where all of Bink runs on a worker) work too: the
// audio functions are proxied to the main thread, the only place a browser allows Web Audio, and the
// ScriptProcessorNode there reads Bink's ring out of the shared memory.

mergeInto(LibraryManager.library, {

  // ---- timer / cpu

  bink_wasm_now__sig: 'd',
  bink_wasm_now: function () {
    return performance.now();
  },

  bink_wasm_cpu_count__sig: 'i',
  bink_wasm_cpu_count: function () {
    return (typeof navigator !== 'undefined' && navigator.hardwareConcurrency) | 0;
  },

  // ---- files (Emscripten FS)

  bink_wasm_file_open__deps: ['$FS'],
  bink_wasm_file_open__sig: 'ip',
  bink_wasm_file_open: function (namePtr) {
    try {
      var stream = FS.open(UTF8ToString(namePtr), 'r');
      return stream.fd;
    } catch (e) {
      return 0;
    }
  },

  bink_wasm_file_size__deps: ['$FS'],
  bink_wasm_file_size__sig: 'di',
  bink_wasm_file_size: function (fd) {
    var stream = FS.getStream(fd);
    if (!stream) {
      return 0;
    }
    var pos = stream.position;
    var size = FS.llseek(stream, 0, 2);
    FS.llseek(stream, pos, 0);
    return size;
  },

  bink_wasm_file_read__deps: ['$FS'],
  bink_wasm_file_read__sig: 'iipi',
  bink_wasm_file_read: function (fd, dest, count) {
    var stream = FS.getStream(fd);
    if (!stream) {
      return 0;
    }
    try {
      return FS.read(stream, HEAPU8, dest, count);
    } catch (e) {
      return 0;
    }
  },

  bink_wasm_file_seek__deps: ['$FS'],
  bink_wasm_file_seek__sig: 'vid',
  bink_wasm_file_seek: function (fd, pos) {
    var stream = FS.getStream(fd);
    if (stream) {
      FS.llseek(stream, pos, 0);
    }
  },

  bink_wasm_file_close__deps: ['$FS'],
  bink_wasm_file_close__sig: 'vi',
  bink_wasm_file_close: function (fd) {
    var stream = FS.getStream(fd);
    if (stream) {
      FS.close(stream);
    }
  },

  // ---- Web Audio

  // Browsers only let a page start audio once the user has tapped, clicked or pressed a key on it (the autoplay policy).
  //   The page's gestures are watched from the moment the module is set up, so that a gesture at any time - before or
  //   after the movie opens - starts the sound: a context opened after one is resumed at once, one opened before it is
  //   resumed inside the gesture handler itself.  iOS Safari does not count pointerdown as such a gesture (a resume()
  //   there stays pending and the context stays suspended), so the events are touchend, click and keydown, and the
  //   listeners stay until the context actually runs.  BinkWebAudioControl(1) from the app's own handler still works
  //   the same way for apps that want to pick the moment.
  $BinkWebAudio__postset: 'BinkWebAudio.watchGesture();',
  $BinkWebAudio: {
    context: null,
    node: null,
    gestured: false,
    wantOn: true,       // Bink's last bink_wasm_audio_control request: a gesture never undoes an off request
    events: ['touchend', 'click', 'keydown'],
    handler: null,

    watchGesture: function () {
      if (typeof document === 'undefined') {
        return;
      }
      BinkWebAudio.handler = function () {
        BinkWebAudio.gestured = true;
        var context = BinkWebAudio.context;
        if (context && context.state === 'running') {
          BinkWebAudio.unwatchGesture();
          return;
        }
        BinkWebAudio.resumeIfAllowed();
      };
      for (var i = 0; i < BinkWebAudio.events.length; ++i) {
        document.addEventListener(BinkWebAudio.events[i], BinkWebAudio.handler, true);
      }
    },

    unwatchGesture: function () {
      if (BinkWebAudio.handler && typeof document !== 'undefined') {
        for (var i = 0; i < BinkWebAudio.events.length; ++i) {
          document.removeEventListener(BinkWebAudio.events[i], BinkWebAudio.handler, true);
        }
      }
      BinkWebAudio.handler = null;
    },

    resumeIfAllowed: function () {
      var context = BinkWebAudio.context;
      if (BinkWebAudio.gestured && BinkWebAudio.wantOn && context && context.state === 'suspended') {
        context.resume();
      }
    },

    // the ring is read on the main thread; in a -pthread build the memory may have grown since this thread last
    //   looked, in which case the cached HEAPF32 view is stale
    heapF32: function () {
      if (typeof wasmMemory !== 'undefined' && HEAPF32.buffer !== wasmMemory.buffer) {
        return new Float32Array(wasmMemory.buffer);
      }
      return HEAPF32;
    },

    // ---- keeping the sound on Bink's clock
    //
    // Bink paces the video on its timer and treats its ring as the device: the first sample it writes is heard as it
    //   is written, and the device takes the rest in real time. Its file carries the audio 750 ms ahead of the video and
    //   it keeps what the ring has no room for in its own track buffer, so any time the device does not take samples
    //   puts the sound behind the picture for good - Bink never measures the device. Here the device is the
    //   ScriptProcessorNode on the browser main thread, which takes nothing while the context starts and while the main
    //   thread is busy (the browser plays silence for a callback that comes late, then runs the late ones back to back),
    //   and whatever it takes is heard one ScriptProcessor buffer plus the context's baseLatency and outputLatency later.
    //   Each such delay stays until Bink's track buffer is full (about 0.5 s behind the picture; Bink then drops the
    //   newest audio).
    //
    // So the callback times its buffer against Bink's clock: sync.anchor is when Bink's sound started (the ring was
    //   primed: Bink's frames_avail reports frames only from then on), sync.frames the ring frames taken since, so frame
    //   sync.frames is due at anchor + frames / rate. When the buffer will be heard comes from the context:
    //   getOutputTimestamp() (the context time leaving the output device now, and when), else the context's clock plus
    //   baseLatency + outputLatency. The callbacks come a little late on a busy main thread, which makes a buffer look
    //   late by that much, so the lowest lateness of the last few callbacks counts: above SKIP_MS the late ring frames
    //   are dropped, below -PAD_MS (the start seen late) the buffer starts with that much silence. A callback that
    //   comes right after the one before is one of those run back to back after a stall: its time says nothing, it only
    //   takes its frames.
    //
    // Bink keeps at most MAX_HELD_MS back: beyond that its track buffer is full and it drops the newest audio, which
    //   cannot be seen from here, so a buffer later than that is taken to be that late and no more.
    //
    // After a drop out (the callback found the ring empty) the library empties its ring once it is full again and
    //   primes it anew; its read position is then back at the start of the ring, and the frames it emptied (a ring's
    //   worth, less up to one of its 10 ms fragments) are counted as gone.
    //
    // A drop out before START_MS of sound is the start-up instead: Bink's open gave a little sound, then nothing ran Bink
    //   (the engine still starting) until its first frame, and Bink's picture clock starts with that frame (a drop out at
    //   Bink's frame 0 or 1 does not reset its timer, it was not started). So the clock starts again when the ring has frames
    //   again: sync.anchor moves there and sync.frames keeps the frames heard so far, which puts the sound back on the
    //   picture (the start that came early is not taken back).
    SKIP_MS: 15,
    PAD_MS: 20,
    // the most Bink holds back past its ring: its track buffer takes 5/4 of its largest frame's audio (the 750 ms lead and
    //   a frame) and starts with 750 ms less its device latency (100 ms) in it, so about 290 ms + 1.25 frames (310 ms at
    //   60 fps, 340 ms at 24 fps); a buffer later than that plus the time from the ring to the output device was dropped by
    //   Bink in part, and only the rest is skipped
    MAX_HELD_MS: 310,
    WINDOW: 8,          // callbacks whose lowest lateness counts
    START_MS: 1000,     // a drop out before this much sound is the start-up (see above)
    POLL_MS: 1000,      // how long the main thread watches for the ring to prime at 2 ms steps (the callbacks see it too)
    SLOW_POLL_MS: 16,   // the watch while the context is not running, past POLL_MS
    sync: { active: false, anchor: -1, frames: 0, poll: 0, base: 0, ptr: 0, ring: 0, last: 0, late: [], restart: false },

    syncStart: function (now) {
      var sync = BinkWebAudio.sync;
      sync.anchor = now;
      if (sync.restart) {
        // the start-up's drop out is over: the frames heard and the ring's start stay
        sync.restart = false;
        sync.last = 0;
        sync.late = [];
        BinkWebAudio.syncStopPoll();
        return;
      }
      sync.frames = 0;
      sync.base = sync.ptr = Number(_bink_wasm_audio_buffer_ptr(0));
      sync.ring = 0;
      sync.last = 0;
      sync.late = [];
      BinkWebAudio.syncStopPoll();
    },

    syncWaitForPrime: function () {
      var sync = BinkWebAudio.sync;
      sync.anchor = -1;
      sync.active = true;
      if (sync.poll || typeof setInterval === 'undefined') {
        return;
      }
      var start = performance.now();
      var step = 2;
      var check = function () {
        var now = performance.now();
        // (past POLL_MS the running context's callbacks see the ring prime; a context that is not running - autoplay waiting
        // for a gesture - runs none, so the poll goes on at SLOW_POLL_MS steps, close enough to a frame, until the ring
        // primes and the clock starts when Bink's sound did. That step costs no more than the game's own frame loop, and the
        // poll ends when the ring primes, the sound goes off or closes, or the context runs)
        var over = now - start > BinkWebAudio.POLL_MS;
        if (!sync.active || !BinkWebAudio.context || (over && BinkWebAudio.context.state === 'running')) {
          BinkWebAudio.syncStopPoll();
        } else if (sync.anchor < 0 && _bink_wasm_audio_frames_avail(0) > 0) {
          BinkWebAudio.syncStart(now);
        } else if (over && step !== BinkWebAudio.SLOW_POLL_MS) {
          step = BinkWebAudio.SLOW_POLL_MS;
          clearInterval(sync.poll);
          sync.poll = setInterval(check, step);
        }
      };
      sync.poll = setInterval(check, step);
    },

    // the callback found the ring empty
    syncDroppedOut: function (context) {
      var sync = BinkWebAudio.sync;
      if (sync.active && sync.anchor >= 0 && sync.frames * 1000 / context.sampleRate < BinkWebAudio.START_MS) {
        sync.restart = true;
        BinkWebAudio.syncWaitForPrime();
      }
    },

    syncStopPoll: function () {
      var sync = BinkWebAudio.sync;
      if (sync.poll) {
        clearInterval(sync.poll);
        sync.poll = 0;
      }
    },

    syncOff: function () {
      BinkWebAudio.syncStopPoll();
      BinkWebAudio.sync.active = false;
      BinkWebAudio.sync.anchor = -1;
      BinkWebAudio.sync.restart = false;
    },

    // before a callback copies: drops late ring frames (returns the frames now readable) or asks for leading silence
    syncCheck: function (event, context, avail, left) {
      var sync = BinkWebAudio.sync;
      var rate = context.sampleRate;
      var now = performance.now();
      var result = { avail: avail, pad: 0 };
      if (sync.anchor < 0) {
        BinkWebAudio.syncStart(now);    // primed since the last look, and the poll did not see it first
      }
      var ptr = Number(_bink_wasm_audio_buffer_ptr(0));
      if (ptr === sync.base && sync.ptr !== sync.base && sync.ring > 0) {
        sync.frames += Math.round(sync.ring * 0.95);   // the library emptied and primed its ring again
      }
      sync.ring = Math.max(sync.ring, (ptr - sync.base) / 4 + avail);
      sync.ptr = ptr;

      var burst = sync.last > 0 && (now - sync.last) < (left * 1000 / rate) / 4;
      sync.last = now;
      if (burst) {
        return result;
      }
      var when = (event.playbackTime > 0) ? event.playbackTime : context.currentTime + left / rate;
      var heard = BinkWebAudio.heardAt(context, when);
      var late = heard - (sync.anchor + sync.frames * 1000 / rate);
      var most = BinkWebAudio.MAX_HELD_MS + (heard - now);
      if (late > most) {
        // later than Bink can hold the sound back: it dropped the rest, so the time line moves on by that much
        sync.anchor += late - most;
        for (var j = 0; j < sync.late.length; ++j) {
          sync.late[j] = Math.min(sync.late[j], most);
        }
        late = most;
      }
      sync.late.push(late);
      if (sync.late.length > BinkWebAudio.WINDOW) {
        sync.late.shift();
      }
      if (sync.late.length < 3) {
        return result;
      }
      var lo = Math.min.apply(null, sync.late);
      var hi = Math.max.apply(null, sync.late);
      var shift = 0;
      if (lo > BinkWebAudio.SKIP_MS) {
        // drop the late frames, keeping this buffer's in the ring (the rest go on the next callbacks)
        var skip = Math.round(lo * rate / 1000);
        while (skip > 0 && avail > left) {
          var n = Math.min(skip, avail - left);
          avail = _bink_wasm_audio_frames_avail(n);
          sync.frames += n;
          skip -= n;
          shift -= n * 1000 / rate;
        }
        sync.ptr = Number(_bink_wasm_audio_buffer_ptr(0));
        result.avail = avail;
      } else if (hi < -BinkWebAudio.PAD_MS) {
        result.pad = Math.min(Math.round(-hi * rate / 1000), left);
        shift = result.pad * 1000 / rate;
      }
      for (var i = 0; i < sync.late.length; ++i) {
        sync.late[i] += shift;
      }
      return result;
    },

    // performance.now() time at which the context time t leaves the output device
    heardAt: function (context, t) {
      var ts = context.getOutputTimestamp ? context.getOutputTimestamp() : null;
      if (ts && ts.contextTime > 0 && ts.performanceTime > 0) {
        return ts.performanceTime + (t - ts.contextTime) * 1000;
      }
      return performance.now() + (t - context.currentTime) * 1000 +
             ((context.baseLatency || 0) + (context.outputLatency || 0)) * 1000;
    },
  },

  // the three Bink exports the audio callback calls are dependencies, so that emcc keeps them without the
  //   program having to list them in EXPORTED_FUNCTIONS
  bink_wasm_audio_open__deps: ['$BinkWebAudio', 'bink_wasm_audio_frames_avail', 'bink_wasm_audio_buffer_ptr', 'bink_wasm_audio_dropped_out'],
  bink_wasm_audio_open__proxy: 'sync',
  bink_wasm_audio_open__sig: 'iiii',
  bink_wasm_audio_open: function (sampleRate, numChannels, bufferFramesMin) {
    var Context = (typeof AudioContext !== 'undefined') ? AudioContext :
                  (typeof webkitAudioContext !== 'undefined') ? webkitAudioContext : null;
    if (!Context) {
      return 0;
    }

    var size = 256;
    while (size < bufferFramesMin && size < 2048) {
      size *= 2;
    }

    // this runs inside a wasm import: an exception here (a rate or channel count the browser refuses,
    //   audio blocked by policy) must become "no sound", not unwind through the wasm code
    var context = null;
    var node = null;
    try {
      context = new Context({ sampleRate: sampleRate, latencyHint: 'interactive' });
      node = context.createScriptProcessor(size, 0, numChannels);
    } catch (e) {
      if (context) {
        context.close();
      }
      return 0;
    }
    node.onaudioprocess = function (event) {
      var output = event.outputBuffer;
      var chans = output.numberOfChannels;
      var channelData = new Array(chans);
      for (var ch = 0; ch < chans; ++ch) {
        channelData[ch] = output.getChannelData(ch);
      }

      var heap = BinkWebAudio.heapF32();
      var start = 0;
      var left = output.length;
      var avail = _bink_wasm_audio_frames_avail(0);
      var sync = BinkWebAudio.sync;

      // keep the sound on Bink's clock (see BinkWebAudio.sync)
      if (avail > 0 && sync.active) {
        var fix = BinkWebAudio.syncCheck(event, context, avail, left);
        avail = fix.avail;
        if (fix.pad > 0) {
          for (var p = 0; p < chans; ++p) {
            channelData[p].fill(0, 0, fix.pad);
          }
          start = fix.pad;
          left -= fix.pad;
        }
      }

      while (left > 0) {
        if (avail === 0) {
          for (var c = 0; c < chans; ++c) {
            channelData[c].fill(0, start);
          }
          BinkWebAudio.syncDroppedOut(context);
          _bink_wasm_audio_dropped_out();
          break;
        }
        if (avail > left) {
          avail = left;
        }
        for (var k = 0; k < chans; ++k) {
          var ptr = Number(_bink_wasm_audio_buffer_ptr(k));
          if (ptr === 0) {
            channelData[k].fill(0, start, start + avail);   // more speakers than Bink channels
          } else {
            var idx = ptr / 4;
            channelData[k].set(heap.subarray(idx, idx + avail), start);
          }
        }
        left -= avail;
        start += avail;
        sync.frames += avail;
        avail = _bink_wasm_audio_frames_avail(avail);
      }
      if (sync.anchor >= 0) {
        sync.ptr = Number(_bink_wasm_audio_buffer_ptr(0));
      }
    };

    node.connect(context.destination);
    BinkWebAudio.context = context;
    BinkWebAudio.node = node;
    BinkWebAudio.wantOn = true;
    BinkWebAudio.syncWaitForPrime();
    BinkWebAudio.resumeIfAllowed();
    return 1;
  },

  bink_wasm_audio_close__deps: ['$BinkWebAudio'],
  bink_wasm_audio_close__proxy: 'sync',
  bink_wasm_audio_close__sig: 'v',
  bink_wasm_audio_close: function () {
    BinkWebAudio.syncOff();
    if (BinkWebAudio.node) {
      BinkWebAudio.node.disconnect();
      BinkWebAudio.context.close();
      BinkWebAudio.node = null;
      BinkWebAudio.context = null;
    }
  },

  bink_wasm_audio_control__deps: ['$BinkWebAudio'],
  bink_wasm_audio_control__proxy: 'sync',
  bink_wasm_audio_control__sig: 'ii',
  bink_wasm_audio_control: function (onoff) {
    var context = BinkWebAudio.context;
    if (!context) {
      return 0;
    }
    // sound off: the device takes nothing and Bink's video goes on, so the time line starts again when it is back on
    if (!onoff) {
      BinkWebAudio.syncOff();
    } else if (!BinkWebAudio.wantOn) {
      BinkWebAudio.syncWaitForPrime();
    }
    BinkWebAudio.wantOn = !!onoff;
    if (onoff) {
      if (context.state === 'running') {
        return 1;
      }
      if (context.state === 'suspended') {
        context.resume();
        return 1;
      }
      if (context.state === 'interrupted') {
        return 1;       // the browser resumes it when the interruption ends
      }
    } else {
      if (context.state === 'suspended') {
        return 1;
      }
      if (context.state === 'running' || context.state === 'interrupted') {
        context.suspend();
        return 1;
      }
    }
    return 0;
  },
});
