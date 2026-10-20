// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;

namespace Jupiter.Implementation
{
	public interface ILastAccessTracker<T>
	{
		bool TryTrackUsed(T record);
	}

	public interface ILastAccessServiceStatus
	{
		bool Running { get; }
	}

	public interface ILastAccessCache<T>
	{
		Task<List<(T, DateTime)>> GetLastAccessedRecords();
	}
}
