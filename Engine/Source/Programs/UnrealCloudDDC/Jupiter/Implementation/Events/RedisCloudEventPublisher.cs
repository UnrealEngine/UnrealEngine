// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Reflection;
using System.Text.Json;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using StackExchange.Redis;

namespace Jupiter.Implementation;

public class RedisCloudEventPublisher : ICloudEventPublisher
{
	private readonly IConnectionMultiplexer _redis;
	private readonly ILogger<RedisCloudEventPublisher> _logger;

	public RedisCloudEventPublisher(IConnectionMultiplexer redis, ILogger<RedisCloudEventPublisher> logger)
	{
		_redis = redis;
		_logger = logger;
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

		_logger.LogDebug("Publishing message {@Message} on channel {Channel}", message, channelName);

		await _redis.GetSubscriber().PublishAsync(new RedisChannel(channelName, RedisChannel.PatternMode.Literal), data);
	}
}