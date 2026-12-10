// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;

namespace EpicGames.UHT.Utils;

/// <summary>
/// Requested resolve phase
/// </summary>
public enum UhtResolvePhase : int
{
	/// <summary>
	/// Initial resolve phase
	/// </summary>
	None,

	/// <summary>
	/// Bind all the super and base structures and classes.  This must be done prior to the other phases so that
	/// UhtSession can verify no loops exist in the super and bases graph.
	/// </summary>
	Bind,

	/// <summary>
	/// Resolve any super references
	/// </summary>
	Bases,

	/// <summary>
	/// Resolve property types that reference other types
	/// </summary>
	Properties,

	/// <summary>
	/// Final resolve phase for anything that needs fully resolved properties.
	/// </summary>
	Final,
}

/// <summary>
/// Basee type for both the UhtType and UhtVerseType that implements the resolve system
/// </summary>

public abstract class UhtResolvable
{
	/// <summary>
	/// Current resolve state.  The UhtResolvePhase is shifted one bit left and the low bit
	/// is used to detect if the given entry is actively being resolved.  If it is, then 
	/// other threads will yield waiting for the active resolver to complete
	/// </summary>
	private int _resolveState = (int)UhtResolvePhase.None * 2;

	/// <summary>
	/// Managed thread id of the thread currently resolving this type, or 0.  Lets a reentrant
	/// Resolve call on the resolving thread (a cycle in referenced types) return instead of
	/// spin-waiting on itself.  Set after winning the resolve CAS, cleared before the resolve
	/// completion is published.
	/// </summary>
	private int _resolvingThreadId;

	/// <summary>
	/// Resolve the type.  To customize behavior, override ResolveSuper, ResolveSelf, or ResolveChildren.
	/// </summary>
	/// <param name="phase">Resolution phase</param>
	public void Resolve(UhtResolvePhase phase)
	{
		int initState = (int)phase << 1;
		int currentState = Interlocked.Add(ref _resolveState, 0);

		// If we are already passed the init phase for this state, then we are good
		if (currentState > initState)
		{
			return;
		}

		// Attempt to make myself the resolve thread for this type.  If we aren't the ones
		// to get the init state, then we have to wait until the thread that did completes
		currentState = Interlocked.CompareExchange(ref _resolveState, initState, currentState);
		if (currentState > initState)
		{
			return;
		}
		else if (currentState == initState)
		{
			// If this thread is the one performing the resolve, this is a reentrant call caused
			// by a cycle in on-demand referenced-type resolves (e.g. mutually referencing
			// structs).  Waiting would deadlock on ourselves; the outer call finishes the work.
			// NOTE: This does not detect deadlocks for circular resolution.  Prior to the resolve
			// system being used, 
			if (_resolvingThreadId == Environment.CurrentManagedThreadId)
			{
				return;
			}
			do
			{
				Thread.Yield();
				currentState = Interlocked.Add(ref _resolveState, 0);
			} while (currentState == initState);
			return;
		}
		else
		{
			_resolvingThreadId = Environment.CurrentManagedThreadId;
			try
			{
				ResolveSuper(phase);
				ResolveSelf(phase);
				ResolveChildren(phase);
			}
			finally
			{
				// Clear before publishing completion so a waiter can never observe a stale id
				// equal to its own thread while the state still reads as in-progress
				_resolvingThreadId = 0;
				Interlocked.Increment(ref _resolveState);
			}
		}
	}

	/// <summary>
	/// Resolve any super types
	/// </summary>
	/// <param name="phase">Resolution phase</param>
	protected virtual void ResolveSuper(UhtResolvePhase phase)
	{
	}

	/// <summary>
	/// Resolve self
	/// </summary>
	/// <param name="phase">Resolution phase</param>
	protected virtual void ResolveSelf(UhtResolvePhase phase)
	{
		return;
	}

	/// <summary>
	/// Resolve children
	/// </summary>
	/// <param name="phase">Resolution phase</param>
	protected abstract void ResolveChildren(UhtResolvePhase phase);
}
