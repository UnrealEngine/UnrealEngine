// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Reflection;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Tables
{

	/// <summary>
	/// Property type options
	/// </summary>
	[Flags]
	public enum UhtPropertyTypeOptions
	{

		/// <summary>
		/// No options
		/// </summary>
		None = 0,

		/// <summary>
		/// Simple property type with just the property type.  (i.e. "int32 MyValue")
		/// Simple types are not required to parse the supplied token list.
		/// </summary>
		Simple = 1 << 0,

		/// <summary>
		/// Use case insensitive string compares
		/// </summary>
		CaseInsensitive = 1 << 1,

		/// <summary>
		/// This property type is to be invoked when there are no keyword matches found
		/// </summary>
		Default = 1 << 2,

		/// <summary>
		/// This property type doesn't reference any engine types an can be resolved immediately
		/// </summary>
		Immediate = 1 << 3,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtPropertyTypeOptionsExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtPropertyTypeOptions inFlags, UhtPropertyTypeOptions testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtPropertyTypeOptions inFlags, UhtPropertyTypeOptions testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtPropertyTypeOptions inFlags, UhtPropertyTypeOptions testFlags, UhtPropertyTypeOptions matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// The phase of UHT where the property is being resolved
	/// </summary>
	public enum UhtPropertyResolvePhase
	{

		/// <summary>
		/// Resolved during the source processing phase.  Immediate property types only.
		/// </summary>
		Parsing,

		/// <summary>
		/// Resolved during the resolve phase.  Non-immediate property types only.
		/// </summary>
		Resolving,
	}

	/// <summary>
	/// Structure defining the arguments used in the delegate to resolve property types
	/// </summary>
	/// <param name="ResolvePhase">Specifies if this is being resolved during the parsing phase or the resolution phase.  Type lookups can not happen during the parsing phase</param>
	/// <param name="PropertySettings">The configuration of the property</param>
	/// <param name="TokenReader">The token reader containing the type</param>
	/// <param name="MatchedToken">The token that matched the delegate unless the delegate is the default resolver.</param>
	public record struct UhtPropertyResolveArgs(UhtPropertyResolvePhase ResolvePhase, UhtPropertySettings PropertySettings, IUhtTokenReader TokenReader, UhtToken MatchedToken)
	{

		/// <summary>
		/// Currently running UHT session
		/// </summary>
		public readonly UhtSession Session => PropertySettings.Outer.Session;

		/// <summary>
		/// UHT configuration
		/// </summary>
		public readonly IUhtConfig Config => Session.Config!;

		/// <summary>
		/// When processing type, make sure that the next token is the expected token
		/// </summary>
		/// <returns>true if there could be more header to process, false if the end was reached.</returns>
		public readonly bool SkipExpectedType()
		{
			if (TokenReader.TryOptional(MatchedToken.Value))
			{
				return true;
			}
			if (PropertySettings.PropertyCategory == UhtPropertyCategory.Member && TokenReader.TryOptional("const"))
			{
				TokenReader.LogError("Const properties are not supported.");
			}
			else
			{
				TokenReader.LogError($"Inappropriate keyword '{TokenReader.PeekToken().Value}' on variable of type '{MatchedToken.Value}'");
			}
			return false;
		}

		/// <summary>
		/// Parse a template type
		/// </summary>
		/// <param name="returnUInterface">If true, return the UInterface instead of the type listed</param>
		/// <returns>Referenced class</returns>
		public readonly UhtClass? ParseTemplateObject(bool returnUInterface)
		{
			if (TokenReader.TryOptional("const"))
			{
				PropertySettings.MetaData.Add(UhtNames.NativeConst, "");
			}

			if (!SkipExpectedType())
			{
				return null;
			}

			bool isNativeConstTemplateArg = false;
			UhtToken identifier = new();
			TokenReader
				.Require('<')
				.Optional("const", () => { isNativeConstTemplateArg = true; })
				.Optional("class")
				.RequireIdentifier((ref UhtToken token) => { identifier = token; })
				.Optional("const", () => { isNativeConstTemplateArg = true; })
				.Require('>');

			if (isNativeConstTemplateArg)
			{
				PropertySettings.MetaData.Add(UhtNames.NativeConstTemplateArg, "");
			}

			Config.RedirectTypeIdentifier(ref identifier);
			UhtClass? returnClass = PropertySettings.Outer.FindType(UhtFindOptions.SourceName | UhtFindOptions.Class, ref identifier, TokenReader) as UhtClass;
			if (returnClass != null && returnClass.AlternateObject != null && returnUInterface)
			{
				returnClass = returnClass.AlternateObject as UhtClass;
			}
			return returnClass;
		}

		/// <summary>
		/// Parse a template type
		/// </summary>
		/// <returns>Referenced class</returns>
		public readonly UhtClass? ParseTemplateClass()
		{
			UhtToken identifier = new();

			if (TokenReader.TryOptional("const"))
			{
				PropertySettings.MetaData.Add(UhtNames.NativeConst, "");
			}

			TokenReader.Optional("class");

			if (!SkipExpectedType())
			{
				return null;
			}

			TokenReader
				.Require('<')
				.Optional("class")
				.RequireIdentifier((ref UhtToken token) => { identifier = token; })
				.Require('>');

			Config.RedirectTypeIdentifier(ref identifier);
			UhtClass? returnClass = PropertySettings.Outer.FindType(UhtFindOptions.SourceName | UhtFindOptions.Class, ref identifier, TokenReader) as UhtClass;
			if (returnClass != null && returnClass.AlternateObject != null)
			{
				returnClass = returnClass.AlternateObject as UhtClass;
			}
			return returnClass;
		}

		/// <summary>
		/// Parse a template type
		/// </summary>
		/// <returns>Referenced class</returns>
		public readonly UhtScriptStruct? ParseTemplateScriptStruct()
		{
			UhtToken identifier = new();

			if (TokenReader.TryOptional("const"))
			{
				PropertySettings.MetaData.Add(UhtNames.NativeConst, "");
			}

			TokenReader.Optional("struct");

			if (!SkipExpectedType())
			{
				return null;
			}

			TokenReader
				.Require('<')
				.Optional("struct")
				.RequireIdentifier((ref UhtToken token) => { identifier = token; })
				.Require('>');

			Config.RedirectTypeIdentifier(ref identifier);
			return PropertySettings.Outer.FindType(UhtFindOptions.SourceName | UhtFindOptions.ScriptStruct, ref identifier, TokenReader) as UhtScriptStruct;
		}

		/// <summary>
		/// Logs message for Object pointers to convert UObject* to TObjectPtr or the reverse
		/// </summary>
		/// <param name="engineBehavior">Expected behavior for engine types</param>
		/// <param name="enginePluginBehavior">Expected behavior for engine plugin types</param>
		/// <param name="nonEngineBehavior">Expected behavior for non-engine types</param>
		/// <param name="pointerTypeDesc">Description of the pointer type</param>
		/// <param name="typeStartPos">Starting character position of the type</param>
		/// <param name="alternativeTypeDesc">Suggested alternate declaration</param>
		/// <exception cref="UhtIceException">Thrown if the behavior type is unexpected</exception>
		public readonly void ConditionalLogPointerUsage(UhtIssueBehavior engineBehavior, UhtIssueBehavior enginePluginBehavior,
			UhtIssueBehavior nonEngineBehavior, string pointerTypeDesc, int typeStartPos, string? alternativeTypeDesc)
		{
			if (PropertySettings.PropertyCategory != UhtPropertyCategory.Member)
			{
				return;
			}

			UhtModule module = PropertySettings.Outer.Module;
			UhtIssueBehavior behavior = nonEngineBehavior;
			if (module.IsPartOfEngine)
			{
				if (module.IsPlugin)
				{
					behavior = enginePluginBehavior;
				}
				else
				{
					behavior = engineBehavior;
				}
			}

			if (behavior == UhtIssueBehavior.AllowSilently)
			{
				return;
			}

			string type = TokenReader.GetStringView(typeStartPos, TokenReader.InputPos - typeStartPos).ToString();
			type = type.Replace("\n", "\\n", StringComparison.Ordinal);
			type = type.Replace("\r", "\\r", StringComparison.Ordinal);
			type = type.Replace("\t", "\\t", StringComparison.Ordinal);

			switch (behavior)
			{
				case UhtIssueBehavior.Disallow:
					if (!String.IsNullOrEmpty(alternativeTypeDesc))
					{
						TokenReader.LogError($"{pointerTypeDesc} usage in member declaration detected [[[{type}]]].  This is disallowed for the target/module, consider {alternativeTypeDesc} as an alternative.");
					}
					else
					{
						TokenReader.LogError($"{pointerTypeDesc} usage in member declaration detected [[[{type}]]].");
					}
					break;

				case UhtIssueBehavior.AllowAndLog:
					if (!String.IsNullOrEmpty(alternativeTypeDesc))
					{
						TokenReader.LogInfo($"{pointerTypeDesc} usage in member declaration detected [[[{type}]]].  Consider {alternativeTypeDesc} as an alternative.");
					}
					else
					{
						TokenReader.LogInfo("{PointerTypeDesc} usage in member declaration detected [[[{Type}]]].");
					}
					break;

				default:
					throw new UhtIceException("Unknown enum value");
			}
		}
	}

	/// <summary>
	/// Delegate invoked to resolve a tokenized type into a UHTProperty type
	/// </summary>
	/// <returns></returns>
	public delegate UhtProperty? UhtResolvePropertyDelegate(UhtPropertyResolveArgs Args);

	/// <summary>
	/// Property type attribute
	/// </summary>
	[AttributeUsage(AttributeTargets.Method, AllowMultiple = true)]
	public sealed class UhtPropertyTypeAttribute : Attribute
	{

		/// <summary>
		/// The expected keyword.  Must be set unless this is the default processor
		/// </summary>
		public string? Keyword { get; set; } = null;

		/// <summary>
		/// Options
		/// </summary>
		public UhtPropertyTypeOptions Options { get; set; } = UhtPropertyTypeOptions.None;
	}

	/// <summary>
	/// Represents a property type as specified by the PropertyTypeAttribute
	/// </summary>
	public struct UhtPropertyType
	{

		/// <summary>
		/// Delegate to invoke
		/// </summary>
		public UhtResolvePropertyDelegate Delegate { get; set; }

		/// <summary>
		/// Options
		/// </summary>
		public UhtPropertyTypeOptions Options { get; set; }
	}

	/// <summary>
	/// Property type table
	/// </summary>
	public class UhtPropertyTypeTable
	{
		private readonly Dictionary<StringView, UhtPropertyType> _caseSensitive = new();
		private readonly Dictionary<StringView, UhtPropertyType> _caseInsensitive = new(StringViewComparer.OrdinalIgnoreCase);
		private UhtPropertyType? _default = null;

		/// <summary>
		/// Return the default processor
		/// </summary>
		public UhtPropertyType Default
		{
			get
			{
				if (_default == null)
				{
					throw new UhtIceException("No property type has been marked as default");
				}
				return (UhtPropertyType)_default;
			}
		}

		/// <summary>
		/// Return the property type associated with the given name
		/// </summary>
		/// <param name="name"></param>
		/// <param name="propertyType">Property type if matched</param>
		/// <returns></returns>
		public bool TryGet(StringView name, out UhtPropertyType propertyType)
		{
			return
				_caseSensitive.TryGetValue(name, out propertyType) ||
				_caseInsensitive.TryGetValue(name, out propertyType);
		}

		/// <summary>
		/// Handle a property type attribute
		/// </summary>
		/// <param name="methodInfo">Method info</param>
		/// <param name="propertyTypeAttribute">Attribute</param>
		/// <exception cref="UhtIceException">Thrown if the property type isn't properly defined.</exception>
		public void OnPropertyTypeAttribute(MethodInfo methodInfo, UhtPropertyTypeAttribute propertyTypeAttribute)
		{
			if (String.IsNullOrEmpty(propertyTypeAttribute.Keyword) && !propertyTypeAttribute.Options.HasAnyFlags(UhtPropertyTypeOptions.Default))
			{
				throw new UhtIceException("A property type must have a keyword or be marked as default");
			}

			UhtPropertyType propertyType = new()
			{
				Delegate = (UhtResolvePropertyDelegate)Delegate.CreateDelegate(typeof(UhtResolvePropertyDelegate), methodInfo),
				Options = propertyTypeAttribute.Options,
			};

			if (propertyTypeAttribute.Options.HasAnyFlags(UhtPropertyTypeOptions.Default))
			{
				if (_default != null)
				{
					throw new UhtIceException("Only one property type dispatcher can be marked as default");
				}
				_default = propertyType;
			}
			else if (!String.IsNullOrEmpty(propertyTypeAttribute.Keyword))
			{
				if (propertyTypeAttribute.Options.HasAnyFlags(UhtPropertyTypeOptions.CaseInsensitive))
				{
					_caseInsensitive.Add(propertyTypeAttribute.Keyword, propertyType);
				}
				else
				{
					_caseSensitive.Add(propertyTypeAttribute.Keyword, propertyType);
				}
			}
		}
	}
}
