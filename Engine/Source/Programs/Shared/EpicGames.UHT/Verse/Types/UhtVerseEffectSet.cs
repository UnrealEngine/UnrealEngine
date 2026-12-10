// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Numerics;
using System.Text;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Individual effects that make up an effect set (uLang EEffect).  Effect specifiers such as &lt;transacts&gt;
/// are converted to a combination of these.
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseEffectSet : int
{
	/// <summary>
	/// No effects (EffectSets::Converges)
	/// </summary>
	None = 0,

	/// <summary>
	/// suspends
	/// </summary>
	Suspends = 1 << 0,

	/// <summary>
	/// decides
	/// </summary>
	Decides = 1 << 1,

	/// <summary>
	/// diverges
	/// </summary>
	Diverges = 1 << 2,

	/// <summary>
	/// reads
	/// </summary>
	Reads = 1 << 3,

	/// <summary>
	/// writes
	/// </summary>
	Writes = 1 << 4,

	/// <summary>
	/// allocates
	/// </summary>
	Allocates = 1 << 5,

	/// <summary>
	/// dictates
	/// </summary>
	Dictates = 1 << 6,

	/// <summary>
	/// no_rollback
	/// </summary>
	NoRollback = 1 << 7,

	/// <summary>
	/// Effects of &lt;transacts&gt; (EffectSets::Transacts)
	/// </summary>
	Transacts = Diverges | Reads | Writes | Allocates | Dictates,

	/// <summary>
	/// Effects of a function without effect specifiers (EffectSets::FunctionDefault)
	/// </summary>
	FunctionDefault = Transacts | NoRollback,

	/// <summary>
	/// Effects of a class or interface without effect specifiers (EffectSets::ClassAndInterfaceDefault)
	/// </summary>
	ClassAndInterfaceDefault = Transacts,
}

/// <summary>
/// Conversions between effect specifiers and effect sets.  Mirrors CSemanticProgram::PopulateEffectDescriptorTable,
/// ConvertEffectClassesToEffectSet, and ConvertEffectSetToEffectClasses.
/// </summary>
static class UhtVerseEffectSetOtherExtensions
{
	/// <summary>
	/// Describes the effect set of an effect specifier (uLang SEffectDescriptor)
	/// </summary>
	/// <param name="Specifier">Effect specifier</param>
	/// <param name="Name">Name of the effect specifier</param>
	/// <param name="EffectSet">Effects added by the specifier</param>
	/// <param name="RescindFromDefault">Effects removed from the default before the effects are added</param>
	/// <param name="MutualExclusions">Specifiers that can't be combined with this specifier</param>
	/// <param name="AllowInDecomposition">If true, the specifier can be used when converting an effect set to specifiers</param>
	private readonly record struct EffectDescriptor(UhtVerseEffects Specifier, string Name, UhtVerseEffectSet EffectSet, UhtVerseEffectSet RescindFromDefault,
		UhtVerseEffects MutualExclusions, bool AllowInDecomposition = true);

	private const UhtVerseEffectSet RescindData = UhtVerseEffectSet.Reads | UhtVerseEffectSet.Writes | UhtVerseEffectSet.Allocates | UhtVerseEffectSet.NoRollback;
	private const UhtVerseEffectSet RescindAll = UhtVerseEffectSet.Diverges | RescindData;

	private static readonly EffectDescriptor[] s_descriptors =
	[
		new(Specifier: UhtVerseEffects.Reads,
			Name: "reads",
			EffectSet: UhtVerseEffectSet.Reads,
			RescindFromDefault: RescindData,
			MutualExclusions: UhtVerseEffects.Transacts,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Writes,
			Name: "writes",
			EffectSet: UhtVerseEffectSet.Writes,
			RescindFromDefault: RescindData,
			MutualExclusions: UhtVerseEffects.Transacts,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Allocates,
			Name: "allocates",
			EffectSet: UhtVerseEffectSet.Allocates,
			RescindFromDefault: RescindData,
			MutualExclusions: UhtVerseEffects.Transacts | UhtVerseEffects.Varies,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Transacts,
			Name: "transacts",
			EffectSet: UhtVerseEffectSet.Transacts,
			RescindFromDefault: RescindData,
			MutualExclusions: UhtVerseEffects.Reads | UhtVerseEffects.Writes | UhtVerseEffects.Allocates | UhtVerseEffects.Varies | UhtVerseEffects.Computes | UhtVerseEffects.Converges,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Computes,
			Name: "computes",
			EffectSet: UhtVerseEffectSet.Diverges,
			RescindFromDefault: RescindAll,
			MutualExclusions: UhtVerseEffects.Transacts | UhtVerseEffects.Varies | UhtVerseEffects.Converges,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Converges,
			Name: "converges",
			EffectSet: UhtVerseEffectSet.None,
			RescindFromDefault: RescindAll,
			MutualExclusions: UhtVerseEffects.Transacts | UhtVerseEffects.Varies | UhtVerseEffects.Computes,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Suspends,
			Name: "suspends",
			EffectSet: UhtVerseEffectSet.Suspends,
			RescindFromDefault: UhtVerseEffectSet.Suspends,
			MutualExclusions: UhtVerseEffects.None,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Decides,
			Name: "decides",
			EffectSet: UhtVerseEffectSet.Decides,
			RescindFromDefault: UhtVerseEffectSet.Decides,
			MutualExclusions: UhtVerseEffects.None,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Predicts,
			Name: "predicts",
			EffectSet: UhtVerseEffectSet.None,
			RescindFromDefault: UhtVerseEffectSet.Dictates,
			MutualExclusions: UhtVerseEffects.None,
			AllowInDecomposition: true),

		new(Specifier: UhtVerseEffects.Varies,
			Name: "varies",
			EffectSet: UhtVerseEffectSet.Transacts,
			RescindFromDefault: RescindData,
			MutualExclusions: UhtVerseEffects.Transacts | UhtVerseEffects.Allocates | UhtVerseEffects.Computes | UhtVerseEffects.Converges,
			AllowInDecomposition: false),
	];

	/// <summary>
	/// Specifiers that can be used when converting an effect set to specifiers.  Like _OrderedEffectDecompositionData,
	/// the specifiers with the most effects are first, and specifiers with the same number of effects are sorted by
	/// name.  This is also the order the specifiers are printed in.
	/// </summary>
#pragma warning disable IDE0052 // Remove unread private member
	private static readonly EffectDescriptor[] s_decomposition = [.. s_descriptors
		.Where(x => x.AllowInDecomposition)
		.OrderByDescending(x => BitOperations.PopCount((uint)x.EffectSet))
		.ThenBy(x => x.Name, StringComparer.Ordinal)];
#pragma warning restore IDE0052 // Remove unread private member

	extension(UhtVerseEffects specifiers)
	{
		/// <summary>
		/// Convert effect specifiers to an effect set (ConvertEffectClassesToEffectSet)
		/// </summary>
		/// <param name="defaultEffectSet">Effects when no specifiers are given (i.e. <see cref="UhtVerseEffectSet.FunctionDefault"/>)</param>
		/// <returns>The effect set or null if the specifiers can't be combined</returns>
		public UhtVerseEffectSet? ToEffectSet(UhtVerseEffectSet defaultEffectSet)
		{
			UhtVerseEffectSet defaultEffects = defaultEffectSet;
			UhtVerseEffectSet addedEffects = UhtVerseEffectSet.None;
			foreach (EffectDescriptor descriptor in s_descriptors)
			{
				if (specifiers.HasAnyFlags(descriptor.Specifier))
				{
					// If this triggers, then the input specifiers has an invalid combination
					if (specifiers.HasAnyFlags(descriptor.MutualExclusions))
					{
						return null;
					}
					defaultEffects &= ~descriptor.RescindFromDefault;
					addedEffects |= descriptor.EffectSet;
				}
			}

			if (specifiers.HasAnyFlags(UhtVerseEffects.Predicts))
			{
				defaultEffects &= ~UhtVerseEffectSet.Dictates;
				addedEffects &= ~UhtVerseEffectSet.Dictates;
			}
			return defaultEffects | addedEffects;
		}

		/// <summary>
		/// Return true if the effect specifiers of a function type give an effect set other than the function default.
		/// Function types with the default effect set are printed as "params->return".
		/// </summary>
		/// <returns>True if the effect set isn't the default</returns>
		public bool IsNonDefaultFunctionEffects()
		{
			return specifiers.ToEffectSet(UhtVerseEffectSet.FunctionDefault) != UhtVerseEffectSet.FunctionDefault;
		}
	}

	extension(UhtVerseEffectSet effectSet)
	{
		/// <summary>
		/// Convert the effect set to the smallest combination of effect specifiers that produces it
		/// (ConvertEffectSetToEffectClasses)
		/// </summary>
		/// <param name="defaultEffectSet">Effects when no specifiers are given (i.e. <see cref="UhtVerseEffectSet.FunctionDefault"/>)</param>
		/// <returns>The effect specifiers or null if no combination produces the effect set</returns>
		public UhtVerseEffects? ToEffectSpecifiers(UhtVerseEffectSet defaultEffectSet)
		{
			UhtVerseEffects? result = null;
			int resultCount = 0;
			Search(0, UhtVerseEffects.None, 0);
			return result;

			// Like the compiler, each specifier is first tried without and then with the specifier, and the first of
			// the smallest combinations is kept
			void Search(int index, UhtVerseEffects candidates, int candidateCount)
			{
				if (index == s_decomposition.Length)
				{
					if ((result == null || candidateCount < resultCount) && candidates.ToEffectSet(defaultEffectSet) == effectSet)
					{
						result = candidates;
#pragma warning disable IDE0059 // Unnecessary assignment of a value
						resultCount = candidateCount;
#pragma warning restore IDE0059 // Unnecessary assignment of a value
					}
					return;
				}
				Search(index + 1, candidates, candidateCount);
				Search(index + 1, candidates | s_decomposition[index].Specifier, candidateCount + 1);
			}
		}
	}

	extension(StringBuilder builder)
	{
		/// <summary>
		/// Append the effect specifiers in the order the compiler prints them, i.e. "&lt;reads&gt;&lt;decides&gt;"
		/// </summary>
		/// <param name="specifiers">Specifiers to append</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendEffectSpecifiers(UhtVerseEffects specifiers)
		{
			foreach (EffectDescriptor descriptor in s_decomposition)
			{
				if (specifiers.HasAnyFlags(descriptor.Specifier))
				{
					builder.Append($"<{descriptor.Name}>");
				}
			}
			return builder;
		}

		/// <summary>
		/// Append the effect specifiers of a function type when they differ from the function default
		/// (CFunctionType::BuildEffectAttributeCode)
		/// </summary>
		/// <param name="specifiers">Effect specifiers of the function type</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendFunctionEffectSpecifiers(UhtVerseEffects specifiers)
		{
			UhtVerseEffectSet? effectSet = specifiers.ToEffectSet(UhtVerseEffectSet.FunctionDefault);

			// Specifiers that can't be combined are an error in the compiler, so print them as given
			if (effectSet == null)
			{
				return builder.AppendEffectSpecifiers(specifiers);
			}
			UhtVerseEffects? canonical = effectSet.Value.ToEffectSpecifiers(UhtVerseEffectSet.FunctionDefault);
			return canonical != null ? builder.AppendEffectSpecifiers(canonical.Value) : builder;
		}
	}

	extension(ReadOnlySpan<char> text)
	{
		/// <summary>
		/// Return the effect specifier with the given name
		/// </summary>
		/// <returns>The specifier or <see cref="UhtVerseEffects.None"/> if the name isn't an effect specifier</returns>
		public UhtVerseEffects ToEffectSpecifier()
		{
			foreach (EffectDescriptor descriptor in s_descriptors)
			{
				if (text.Equals(descriptor.Name, StringComparison.Ordinal))
				{
					return descriptor.Specifier;
				}
			}
			return UhtVerseEffects.None;
		}
	}
}
