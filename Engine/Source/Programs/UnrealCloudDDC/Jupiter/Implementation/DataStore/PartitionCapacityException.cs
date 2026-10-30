// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using Jupiter.Common;

namespace Jupiter.DataStore;

/// <summary>A local representation limit, requiring retry or capacity remediation; never corrupt log input.</summary>
public class PartitionCapacityException(string message) : InvalidOperationException(message);

/// <summary>Transient pending pressure. Foreground callers may retry; replay must retain its inclusive cursor.</summary>
public sealed class PartitionAdmissionException(string message) : RemoteServiceException(message)
{
	/// <summary>Whether this incremental replay failure was accepted for background retry, not whether it has recovered.</summary>
	internal bool ReplayRetryScheduled { get; set; }
}
