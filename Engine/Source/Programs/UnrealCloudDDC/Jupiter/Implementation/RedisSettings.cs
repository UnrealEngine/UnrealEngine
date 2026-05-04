// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel.DataAnnotations;

namespace Jupiter.Implementation;

public class RedisSettings
{
	/// <summary>
	/// Redis connection string
	/// </summary>
	///
	[Required]
	public string ConnectionString { get; set; } = null!;

	public bool Enabled { get; set; } = false;
}