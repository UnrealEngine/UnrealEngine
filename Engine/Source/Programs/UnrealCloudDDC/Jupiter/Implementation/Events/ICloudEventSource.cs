// Copyright Epic Games, Inc. All Rights Reserved.

using System;

namespace Jupiter.Implementation;

public interface ICloudEventSource
{
	public event Action<DataStoreNewSegmentMessage> OnNewDataStoreSegment;
	public event Action<DataStoreNewSegmentIdMessage> OnNewDataStoreSegmentId;
}