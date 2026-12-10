// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading.Tasks;

namespace Jupiter.Implementation;

public interface ICloudEventPublisher
{
	public Task PublishMessageAsync<T>(T message);
}

[AttributeUsage(AttributeTargets.Class, AllowMultiple = false)]
public sealed class CloudEventMessageChannelAttribute(string channelName) : Attribute
{
	public string ChannelName { get; } = channelName;
}

/// <summary>
/// A cloud event publisher that dispatches events to subscribers within this single instance only (in-process),
/// without an external broker like Redis. It acts as both the publisher and the source so that components in this
/// instance (such as the data store table log service) react to events this instance produces. Used when no
/// distributed event system is configured.
/// </summary>
public class LocalCloudEventPublisher : ICloudEventPublisher, ICloudEventSource
{
	public event Action<DataStoreNewSegmentMessage>? OnNewDataStoreSegment;
	public event Action<DataStoreNewSegmentIdMessage>? OnNewDataStoreSegmentId;

	public Task PublishMessageAsync<T>(T message)
	{
		switch (message)
		{
			case DataStoreNewSegmentMessage newSegment:
				OnNewDataStoreSegment?.Invoke(newSegment);
				break;
			case DataStoreNewSegmentIdMessage newSegmentId:
				OnNewDataStoreSegmentId?.Invoke(newSegmentId);
				break;
		}

		return Task.CompletedTask;
	}
}