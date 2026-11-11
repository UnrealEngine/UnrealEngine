// Copyright Epic Games, Inc. All Rights Reserved.

var mongoose = require('mongoose');

/**
 * Caller timeouts: one record holding the whole list, so each save replaces it in one write
 */
var callerTimeoutsSchema = new mongoose.Schema({
  name: { type: String, index: true },
  timeouts: [ {} ]
});

module.exports = mongoose.model('CallerTimeouts', callerTimeoutsSchema);
