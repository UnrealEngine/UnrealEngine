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

  $BinkWebAudio: {
    context: null,
    node: null,
    wantOn: true,       // Bink's last bink_wasm_audio_control request
    resume: null,       // the first-input listener while one is registered
    unlisten: function () {
      if (BinkWebAudio.resume && typeof document !== 'undefined') {
        var resume = BinkWebAudio.resume;
        ['pointerdown', 'keydown', 'touchend'].forEach(function (type) { document.removeEventListener(type, resume, true); });
      }
      BinkWebAudio.resume = null;
    },
  },

  // Web Audio exists on the page's main thread only, and Bink opens its sound from a worker thread (the engine itself runs
  // on one): the audio calls run on the main thread
  // the audio callback pulls samples through three of the library's own exports: listed here so the link keeps and exports them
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

      var start = 0;
      var left = output.length;
      var avail = _bink_wasm_audio_frames_avail(0);

      while (left > 0) {
        if (avail === 0) {
          for (var c = 0; c < chans; ++c) {
            channelData[c].fill(0, start);
          }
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
            channelData[k].set(HEAPF32.subarray(idx, idx + avail), start);
          }
        }
        left -= avail;
        start += avail;
        avail = _bink_wasm_audio_frames_avail(avail);
      }
    };

    node.connect(context.destination);
    BinkWebAudio.unlisten();
    BinkWebAudio.context = context;
    BinkWebAudio.node = node;
    BinkWebAudio.wantOn = true;
    // A browser starts audio only after the viewer interacts with the page: resume at the first input if it began suspended,
    // unless Bink has turned the sound off meanwhile
    if (context.state === 'suspended' && typeof document !== 'undefined') {
      var resume = function () {
        if (BinkWebAudio.context === context && BinkWebAudio.wantOn && context.state !== 'running' && context.state !== 'closed') {
          context.resume();
        }
        BinkWebAudio.unlisten();
      };
      BinkWebAudio.resume = resume;
      ['pointerdown', 'keydown', 'touchend'].forEach(function (type) { document.addEventListener(type, resume, true); });
    }
    return 1;
  },

  bink_wasm_audio_close__deps: ['$BinkWebAudio'],
  bink_wasm_audio_close__proxy: 'sync',
  bink_wasm_audio_close__sig: 'v',
  bink_wasm_audio_close: function () {
    BinkWebAudio.unlisten();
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
    // remembered, so a later first-input resume or the end of an interruption doesn't undo an off request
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
