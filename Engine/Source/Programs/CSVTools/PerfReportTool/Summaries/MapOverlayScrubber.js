// Copyright Epic Games, Inc. All Rights Reserved.

// The map summary's timeline scrubber. Embedded in PerfReportTool and written into reports by MapOverlaySummary,
// followed by a call with the scrubber's data: (function (cfg) { ... })({ ...data... });
// It moves a marker along the player path on each map image, and with Sync graphs on drives every graph in the report
// to the same CSV frame through CsvToSvg's frame sync (window.csvGraphSyncFrame and the csvgraphsync/csvgraphscrub events).
(function (cfg) {
  var root = document.getElementById(cfg.id);
  if (!root) {
    return;
  }
  function part(role) {
    return root.querySelector('[data-role=' + role + ']');
  }

  // Per-frame arrays are stored as differences from the previous frame; turn them back into values
  function decodeDeltas(values) {
    for (var i = 1; i < values.length; i++) {
      values[i] += values[i - 1];
    }
    return values;
  }
  cfg.overlays.forEach(function (overlay) {
    decodeDeltas(overlay.x);
    decodeDeltas(overlay.y);
    if (overlay.z) {
      decodeDeltas(overlay.z);
    }
  });
  if (cfg.timeMs) {
    decodeDeltas(cfg.timeMs);
  }

  var playButton = part('play'), speedSelect = part('speed'), slider = part('slider');
  var frameInput = part('frame'), eventSelect = part('events'), syncCheckbox = part('sync'), readout = part('readout');
  // Frames are sample indices into the per-frame arrays. The CSV frame, which is what the graphs and the user see, is
  // offset from the index when the report's stats were cropped.
  var maxFrame = cfg.frameCount - 1;
  var currentFrame = 0;
  function csvFrame(frame) {
    return frame + cfg.frameOffset;
  }
  var separator = String.fromCharCode(0xB7), playLabel = String.fromCharCode(0x25B6) + ' Play', pauseLabel = String.fromCharCode(0x23F8) + ' Pause';

  // Each map image, with every overlay's position on it per frame (positions[i] matches cfg.overlays[i])
  var maps = cfg.svgs.filter(function (map) {
    map.svg = document.getElementById(map.id);
    map.markers = cfg.overlays.map(function (overlay) { return document.getElementById(map.id + '_marker' + overlay.index); });
    map.positions.forEach(function (position) {
      decodeDeltas(position.x);
      decodeDeltas(position.y);
    });
    return map.svg !== null;
  });
  function frameTimeMs(frame) {
    return cfg.timeMs ? cfg.timeMs[frame] : frame * 1000 / 60;
  }
  function formatTime(ms) {
    var minutes = Math.floor(ms / 60000), seconds = (ms - minutes * 60000) / 1000;
    return minutes + ':' + (seconds < 10 ? '0' : '') + seconds.toFixed(1);
  }

  // Whether an overlay (player) has a position at a frame: before its start event it isn't on the map yet
  function overlayActive(overlay, frame) {
    return frame >= overlay.startFrame && frame < overlay.x.length;
  }

  function render() {
    maps.forEach(function (map) {
      cfg.overlays.forEach(function (overlay, i) {
        var marker = map.markers[i];
        if (!marker) {
          return;
        }
        if (!overlayActive(overlay, currentFrame)) {
          marker.setAttribute('visibility', 'hidden');
          return;
        }
        var position = map.positions[i];
        marker.setAttribute('transform', 'translate(' + position.x[currentFrame] + ',' + position.y[currentFrame] + ')');
        marker.setAttribute('visibility', 'visible');
      });
    });

    if (document.activeElement !== slider) {
      slider.value = currentFrame;
    }
    if (document.activeElement !== frameInput) {
      frameInput.value = csvFrame(currentFrame);
    }
    var text = 'Frame ' + csvFrame(currentFrame) + ' / ' + csvFrame(maxFrame);
    if (cfg.timeMs) {
      text += '  ' + separator + '  t=' + formatTime(cfg.timeMs[currentFrame]);
    }
    cfg.overlays.forEach(function (overlay) {
      if (overlayActive(overlay, currentFrame)) {
        var values = [overlay.x, overlay.y, overlay.z];
        text += '  ' + separator + ' ';
        for (var i = 0; i < overlay.statNames.length; i++) {
          text += ' ' + overlay.statNames[i] + '=' + values[i][currentFrame];
        }
      }
    });
    readout.textContent = text;

    if (syncCheckbox.checked) {
      sendGraphFrame(csvFrame(currentFrame));
    }
  }

  function setFrame(frame) {
    frame = Math.round(frame);
    if (isNaN(frame)) {
      return;
    }
    frame = Math.min(Math.max(frame, 0), maxFrame);
    // Playback asks for the same frame on most animation frames, and redrawing every graph for nothing is expensive
    if (frame === currentFrame) {
      return;
    }
    currentFrame = frame;
    render();
  }
  // A frame picked by the user, which stops playback
  function seek(frame) {
    stop();
    setFrame(frame);
  }

  // Playback, in real time when frame times are available
  var playing = false, playTimeMs = 0, lastWallTimeMs = 0, animationFrameId = 0;
  function tick(now) {
    playTimeMs += (now - lastWallTimeMs) * parseFloat(speedSelect.value);
    lastWallTimeMs = now;
    var frame = currentFrame;
    while (frame < maxFrame && frameTimeMs(frame + 1) <= playTimeMs) {
      frame++;
    }
    setFrame(frame);
    if (frame >= maxFrame) {
      stop();
    } else {
      animationFrameId = requestAnimationFrame(tick);
    }
  }
  function play() {
    if (currentFrame >= maxFrame) {
      setFrame(0);
    }
    playing = true;
    playTimeMs = frameTimeMs(currentFrame);
    lastWallTimeMs = performance.now();
    playButton.textContent = pauseLabel;
    animationFrameId = requestAnimationFrame(tick);
  }
  function stop() {
    playing = false;
    cancelAnimationFrame(animationFrameId);
    playButton.textContent = playLabel;
  }

  // Graph sync. The graphs show their own line and values at the synced frame, and send csvgraphscrub when they're
  // pressed or dragged. Graphs fetched after page load read window.csvGraphSyncFrame as they arrive.
  function sendGraphFrame(frame) {
    window.csvGraphSyncFrame = frame;
    document.dispatchEvent(new CustomEvent('csvgraphsync', { detail: { frame: frame } }));
  }
  syncCheckbox.addEventListener('change', function () {
    sendGraphFrame(syncCheckbox.checked ? csvFrame(currentFrame) : null);
  });
  document.addEventListener('csvgraphscrub', function (evt) {
    if (syncCheckbox.checked) {
      seek(evt.detail.frame - cfg.frameOffset);
    }
  });

  slider.addEventListener('input', function () { seek(+slider.value); });
  function commitFrameInput() {
    if (frameInput.value.trim() !== '') {
      seek(+frameInput.value - cfg.frameOffset);
    }
    // Show the frame actually used, after clamping and rounding
    frameInput.value = csvFrame(currentFrame);
  }
  frameInput.addEventListener('change', commitFrameInput);
  // Browsers don't reliably send change for Enter in a number input that keeps focus
  frameInput.addEventListener('keydown', function (evt) {
    if (evt.key === 'Enter') {
      commitFrameInput();
    }
  });
  playButton.addEventListener('click', function () { playing ? stop() : play(); });

  if (cfg.events.length > 0) {
    cfg.events.forEach(function (ev) {
      var option = document.createElement('option');
      option.value = ev.frame;
      option.textContent = ev.name + ' (' + csvFrame(ev.frame) + ')';
      eventSelect.appendChild(option);
    });
    eventSelect.addEventListener('change', function () {
      if (eventSelect.value !== '') {
        seek(+eventSelect.value);
      }
    });
    // Back to the prompt once done, but not on change, so the arrow keys can step through the events
    eventSelect.addEventListener('blur', function () {
      eventSelect.selectedIndex = 0;
    });
  } else {
    eventSelect.style.display = 'none';
  }

  // Clicking near the path jumps to the closest frame
  maps.forEach(function (map) {
    map.svg.addEventListener('click', function (evt) {
      var screenTransform = map.svg.getScreenCTM();
      if (!screenTransform) {
        return;
      }
      var point = map.svg.createSVGPoint();
      point.x = evt.clientX;
      point.y = evt.clientY;
      point = point.matrixTransform(screenTransform.inverse());
      var bestFrame = -1, bestDistanceSq = cfg.clickRadius * cfg.clickRadius;
      cfg.overlays.forEach(function (overlay, i) {
        var position = map.positions[i];
        for (var frame = overlay.startFrame; frame < overlay.x.length; frame++) {
          var dx = position.x[frame] - point.x, dy = position.y[frame] - point.y;
          if (dx * dx + dy * dy < bestDistanceSq) {
            bestDistanceSq = dx * dx + dy * dy;
            bestFrame = frame;
          }
        }
      });
      if (bestFrame >= 0) {
        seek(bestFrame);
      }
    });
  });

  root.style.display = '';
  render();
})
