// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;

namespace Gauntlet.SelfTest
{
	/// <summary>Left out of a TestGauntlet run with no -Test or -Group; runs when named or grouped.</summary>
	[AttributeUsage(AttributeTargets.Class, Inherited = false)]
	public sealed class OptInTestAttribute : Attribute
	{
	}

	internal static class SelfTestSelection
	{
		internal static IEnumerable<string> DefaultTestNames(IEnumerable<Type> InTypes)
		{
			return InTypes.Where(T => !T.IsDefined(typeof(OptInTestAttribute), false)).Select(T => T.FullName).OrderBy(S => S);
		}
	}
}
