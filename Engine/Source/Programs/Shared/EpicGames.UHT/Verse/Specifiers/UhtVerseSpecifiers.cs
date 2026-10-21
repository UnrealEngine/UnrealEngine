// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tables;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Specifiers;

/// <summary>
/// Standard Verse specifiers.  The names match the attribute classes in CSemanticProgram.
/// </summary>
[UnrealHeaderTool]
public static class UhtVerseSpecifiers
{
	#region Helpers
	private static void SetAccessLevel(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier, UhtVerseAccessLevel accessLevel)
	{
		UhtVerseType type = context.Type;
		if (context.TableName == UhtVerseTableNames.Var)
		{
			if (type is UhtVerseData data)
			{
				CheckAccessLevel(type, specifier, data.VarAccessLevel);
				data.VarAccessLevel = accessLevel;
			}
		}
		else if (context.TableName == UhtVerseTableNames.ClassMacro)
		{
			if (type is UhtVerseClass classType)
			{
				CheckAccessLevel(type, specifier, classType.ConstructorAccessLevel);
				classType.ConstructorAccessLevel = accessLevel;
			}
		}
		else
		{
			CheckAccessLevel(type, specifier, type.AccessLevel);
			type.AccessLevel = accessLevel;
		}
		if (accessLevel == UhtVerseAccessLevel.Scoped)
		{
			type.ScopedAccessArgument = specifier.Argument;
		}
	}

	private static void CheckAccessLevel(UhtVerseType type, UhtVerseSpecifier specifier, UhtVerseAccessLevel existing)
	{
		if (existing != UhtVerseAccessLevel.Default)
		{
			type.LogError(specifier.LineNumber, $"The access level specifier '{specifier.Name}' conflicts with the previous access level '{existing}'");
		}
	}

	private static void SetFlags(UhtVerseSpecifierContext context, UhtVerseTypeFlags flags)
	{
		context.Type.TypeFlags |= flags;
	}

	private static void SetEffects(UhtVerseSpecifierContext context, UhtVerseEffects effects)
	{
		switch (context.Type)
		{
			case UhtVerseFunction function:
				function.Effects |= effects;
				break;
			case UhtVerseClass classType:
				classType.ConstructorEffects |= effects;
				break;
		}
	}
	#endregion

	#region Access levels
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "public")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "public")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "public")]
	private static void PublicSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.Public);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "protected")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "protected")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "protected")]
	private static void ProtectedSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.Protected);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "private")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "private")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "private")]
	private static void PrivateSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.Private);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "internal")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "internal")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "internal")]
	private static void InternalSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.Internal);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "scoped")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "scoped")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "scoped")]
	private static void ScopedSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.Scoped);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "epic_internal")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Var, Specifier = "epic_internal")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "epic_internal")]
	private static void EpicInternalSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetAccessLevel(context, specifier, UhtVerseAccessLevel.EpicInternal);
	}
	#endregion

	#region Definition specifiers
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "native")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "native")]
	private static void NativeSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Native);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "native_callable")]
	private static void NativeCallableSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.NativeCallable);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "override")]
	private static void OverrideSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Override);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "final")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "final")]
	private static void FinalSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Final);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "localizes")]
	private static void LocalizesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Localizes);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "constructor")]
	private static void ConstructorSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Constructor);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "intrinsic")]
	private static void IntrinsicSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Intrinsic);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "predicts")]
	private static void PredictsDefinitionSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Predicts);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "getter")]
	private static void GetterSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Getter);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Definition, Specifier = "setter")]
	private static void SetterSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Setter);
	}
	#endregion

	#region Type macro specifiers
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "abstract")]
	private static void AbstractSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Abstract);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "concrete")]
	private static void ConcreteSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Concrete);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "unique")]
	private static void UniqueSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Unique);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "castable")]
	private static void CastableSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Castable);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "final_super")]
	private static void FinalSuperSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.FinalSuper);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "final_super_base")]
	private static void FinalSuperBaseSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.FinalSuperBase);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "persistable")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.EnumMacro, Specifier = "persistable")]
	private static void PersistableSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Persistable);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "persistent")]
	private static void PersistentSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Persistent);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "module_scoped_var_weak_map_key")]
	private static void ModuleScopedVarWeakMapKeySpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.ModuleScopedVarWeakMapKey);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "uht_comparable")]
	private static void UhtComparableSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.UhtComparable);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.EnumMacro, Specifier = "open")]
	private static void OpenSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Open);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.EnumMacro, Specifier = "closed")]
	private static void ClosedSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetFlags(context, UhtVerseTypeFlags.Closed);
	}
	#endregion

	#region Effect specifiers
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "suspends")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "suspends")]
	private static void SuspendsSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Suspends);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "decides")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "decides")]
	private static void DecidesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Decides);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "transacts")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "transacts")]
	private static void TransactsSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Transacts);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "varies")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "varies")]
	private static void VariesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Varies);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "computes")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "computes")]
	private static void ComputesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Computes);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "converges")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "converges")]
	private static void ConvergesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Converges);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "reads")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "reads")]
	private static void ReadsSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Reads);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "writes")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "writes")]
	private static void WritesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Writes);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "allocates")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "allocates")]
	private static void AllocatesSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Allocates);
	}

	[UhtVerseSpecifier(Extends = UhtVerseTableNames.Effect, Specifier = "predicts")]
	[UhtVerseSpecifier(Extends = UhtVerseTableNames.ClassMacro, Specifier = "predicts")]
	private static void PredictsSpecifier(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier)
	{
		SetEffects(context, UhtVerseEffects.Predicts);
	}
	#endregion
}
