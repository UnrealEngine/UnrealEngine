// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Reflection;
using System.Text.Json;
using System.Threading.Tasks;
using StackExchange.Redis;

namespace Jupiter.Implementation;

public class RedisCloudEventPublisher : ICloudEventPublisher
{
	private readonly IConnectionMultiplexer _redis;

	public RedisCloudEventPublisher(IConnectionMultiplexer redis)
	{
		_redis = redis;
	}

	public async Task PublishMessageAsync<T>(T message)
	{
		CloudEventMessageChannelAttribute? messageAttribute = typeof(T).GetCustomAttribute<CloudEventMessageChannelAttribute>();

		if (messageAttribute == null)
		{
			throw new Exception($"To publish messages they need to be annotated with {nameof(CloudEventMessageChannelAttribute)}");
		}

		string channelName = messageAttribute.ChannelName;
		byte[] data = JsonSerializer.SerializeToUtf8Bytes(message);
		await _redis.GetSubscriber().PublishAsync(new RedisChannel(channelName, RedisChannel.PatternMode.Literal), data);
	}
}