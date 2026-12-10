// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace Jupiter.Implementation;

public interface ICloudEventSource
{
	public event Action<DataStoreNewSegmentMessage> OnNewDataStoreSegment;
	public event Action<DataStoreNewSegmentIdMessage> OnNewDataStoreSegmentId;
}