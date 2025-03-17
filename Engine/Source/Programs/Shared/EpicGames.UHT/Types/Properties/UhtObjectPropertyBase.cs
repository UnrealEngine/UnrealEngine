// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// How the object property appeared in the code
	/// </summary>
	public enum UhtObjectCppForm
	{

		/// <summary>
		/// Existing native (raw pointer or TObjectPtr)
		/// </summary>
		Native,

		/// <summary>
		/// TObjectPtr
		/// </summary>
		TObjectPtr,

		/// <summary>
		/// TNonNullPtr
		/// </summary>
		TNonNullPtr,

		/// <summary>
		/// TSubclassOf
		/// </summary>
		TSubclassOf,

		/// <summary>
		/// verse::type
		/// </summary>
		VerseType,

		/// <summary>
		/// verse::castable_type
		/// </summary>
		VerseCastableType,

		/// <summary>
		/// verse::subtype
		/// </summary>
		VerseSubtype,

		/// <summary>
		/// verse:castable_subtype
		/// </summary>
		VerseCastableSubtype,

		/// <summary>
		/// TInterfaceInstance
		/// </summary>
		TInterfaceInstance,
	}

	/// <summary>
	/// Collection of extension methods for UhtObjectCppForm
	/// </summary>
	public static class UhtObjectCppFormExtensions
	{

		/// <summary>
		/// Return a CppForm used when doing IsSameType checks
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <returns>CppForm to be used in same type checks</returns>
		public static UhtObjectCppForm GetSameTypeCppForm(this UhtObjectCppForm cppForm)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
					return UhtObjectCppForm.Native;

				case UhtObjectCppForm.TInterfaceInstance:
				case UhtObjectCppForm.TNonNullPtr:
				case UhtObjectCppForm.TSubclassOf:
				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
					return cppForm;

				default:
					throw new NotImplementedException();
			}
		}

		/// <summary>
		/// Returns true if this CppForm needs a verse where clause
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <returns>True if the verse name needs a where clause</returns>
		public static bool NeedsWhereClause(this UhtObjectCppForm cppForm)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
				case UhtObjectCppForm.TInterfaceInstance:
				case UhtObjectCppForm.TNonNullPtr:
				case UhtObjectCppForm.TSubclassOf:
					return false;

				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
					return true;

				default:
					throw new NotImplementedException();
			}
		}

		/// <summary>
		/// Return the P_GET macro text based on the cpp form
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <param name="nativeText">Text for the native form</param>
		/// <returns>P_GET macro text</returns>
		/// <exception cref="NotImplementedException"></exception>
		public static string GetPGetMacroText(this UhtObjectCppForm cppForm, string nativeText)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
					return nativeText;

				case UhtObjectCppForm.TObjectPtr:
					return "OBJECTPTR";

				case UhtObjectCppForm.TNonNullPtr:
					return "NONNULLPTROBJECT";

				case UhtObjectCppForm.TSubclassOf:
					return "OBJECT";

				case UhtObjectCppForm.VerseType:
					return "VERSETYPE";

				case UhtObjectCppForm.VerseCastableType:
					return "VERSECASTABLETYPE";

				case UhtObjectCppForm.VerseSubtype:
					return "VERSESUBTYPE";

				case UhtObjectCppForm.VerseCastableSubtype:
					return "VERSECASTABLESUBTYPE";

				case UhtObjectCppForm.TInterfaceInstance:
					return "INTERFACEINSTANCE";

				default:
					throw new NotImplementedException();
			}
		}

		/// <summary>
		/// Returns the PGET argument type for the given CppForm
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <returns></returns>
		/// <exception cref="NotImplementedException"></exception>
		public static UhtPGetArgumentType GetPGetArgumentType(this UhtObjectCppForm cppForm)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
					return UhtPGetArgumentType.None;

				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
				case UhtObjectCppForm.TNonNullPtr:
				case UhtObjectCppForm.TSubclassOf:
				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
				case UhtObjectCppForm.TInterfaceInstance:
					return UhtPGetArgumentType.TypeText;

				default:
					throw new NotImplementedException();
			}
		}

		/// <summary>
		/// Return true if this form needs the NO_PTR option
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <returns></returns>
		/// <exception cref="NotImplementedException"></exception>
		public static bool GetPGetPassAsNoPtr(this UhtObjectCppForm cppForm)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
				case UhtObjectCppForm.TInterfaceInstance:
				case UhtObjectCppForm.TNonNullPtr:
				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
					return false;

				case UhtObjectCppForm.TSubclassOf:
					return true;

				default:
					throw new NotImplementedException();
			}
		}

		/// <summary>
		/// Based on the cpp form, update the property settings
		/// </summary>
		/// <param name="cppForm">The form in question</param>
		/// <param name="property">Property to be updated</param>
		public static void InitializeProperty(this UhtObjectCppForm cppForm, UhtObjectPropertyBase property)
		{
			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
					break;

				case UhtObjectCppForm.TInterfaceInstance:
				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
					// TODO: struct FInterfaceTraits::"ObjectMustImplement"
					//if (property.Class.ClassType == UhtClassType.Interface)
					//{
					//	property.MetaData.Add("MustImplement", property.Class.PathName);
					//}
					//property.MetaData.Add("AllowAbstract", "True");
					break;

				case UhtObjectCppForm.TObjectPtr:
					property.PropertyFlags |= EPropertyFlags.TObjectPtr | EPropertyFlags.UObjectWrapper;
					property.PropertyCaps |= UhtPropertyCaps.PassCppArgsByRef;
					break;

				case UhtObjectCppForm.TSubclassOf:
					property.PropertyFlags |= EPropertyFlags.UObjectWrapper;
					break;

				case UhtObjectCppForm.TNonNullPtr:
					property.PropertyFlags |= EPropertyFlags.NonNullable;
					break;

				default:
					throw new NotImplementedException();
			}

		}
	}

	/// <summary>
	/// FObjectPropertyBase
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "ObjectPropertyBase", IsProperty = true)]
	public abstract class UhtObjectPropertyBase : UhtProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "ObjectPropertyBase";

		/// <inheritdoc/>
		protected override string CppTypeText => "Object";

		/// <inheritdoc/>
		protected override string PGetMacroText => CppForm.GetPGetMacroText("OBJECT");

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => CppForm.GetPGetArgumentType();

		/// <inheritdoc/>
		protected override bool PGetPassAsNoPtr => CppForm.GetPGetPassAsNoPtr();

		/// <summary>
		/// Referenced UCLASS
		/// </summary>
		[JsonConverter(typeof(UhtTypeSourceNameJsonConverter<UhtClass>))]
		public UhtClass Class { get; set; }

		/// <summary>
		/// Referenced UCLASS for class properties
		/// </summary>
		[JsonConverter(typeof(UhtNullableTypeSourceNameJsonConverter<UhtClass>))]
		public UhtClass? MetaClass { get; set; }

		/// <summary>
		/// The form that the object property appeared in the code
		/// </summary>
		public UhtObjectCppForm CppForm { get; init; } = UhtObjectCppForm.Native;

		/// <summary>
		/// Construct a property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Source code form of the property</param>
		/// <param name="classObj">Referenced UCLASS (a.k.a. PropertyClass)</param>
		/// <param name="metaClass">Referenced UCLASS used by class properties</param>
		/// <param name="extraFlags">Extra flags to apply to the property.</param>
		protected UhtObjectPropertyBase(UhtPropertySettings propertySettings, UhtObjectCppForm cppForm, UhtClass classObj, UhtClass? metaClass, EPropertyFlags extraFlags = EPropertyFlags.None) : base(propertySettings)
		{
			CppForm = cppForm;
			Class = classObj;
			MetaClass = metaClass;
			PropertyFlags |= extraFlags;

			// Based on the form, perform more initialization
			CppForm.InitializeProperty(this);

			// This applies to EVERYTHING including raw pointer
			// Imply const if it's a parameter that is a pointer to a const class
			// NOTE: We shouldn't be automatically adding const param because in some cases with functions and blueprint native event, the 
			// generated code won't match.  For now, just disabled the auto add in that case and check for the error in the validation code.
			// Otherwise, the user is not warned and they will get compile errors.
			if (propertySettings.PropertyCategory != UhtPropertyCategory.Member && Class.ClassFlags.HasAnyFlags(EClassFlags.Const) && !propertySettings.Options.HasAnyFlags(UhtPropertyOptions.NoAutoConst))
			{
				PropertyFlags |= EPropertyFlags.ConstParm;
			}

			PropertyCaps &= ~(UhtPropertyCaps.CanHaveConfig);
			if (Session.Config!.AreRigVMUObjectPropertiesEnabled)
			{
				PropertyCaps |= UhtPropertyCaps.SupportsRigVM;
			}
		}

		/// <inheritdoc/>
		protected override bool ResolveSelf(UhtResolvePhase phase)
		{
			bool results = base.ResolveSelf(phase);
			switch (phase)
			{
				case UhtResolvePhase.Final:
					if (Class.HierarchyHasAnyClassFlags(EClassFlags.DefaultToInstanced))
					{
						PropertyFlags |= (EPropertyFlags.InstancedReference | EPropertyFlags.ExportObject) & ~DisallowPropertyFlags;
					}
					break;
			}
			return results;
		}

		/// <inheritdoc/>
		public override bool ScanForInstancedReferenced(bool deepScan)
		{
			return !DisallowPropertyFlags.HasAnyFlags(EPropertyFlags.InstancedReference) && Class.HierarchyHasAnyClassFlags(EClassFlags.DefaultToInstanced);
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool templateProperty)
		{
			collector.AddCrossModuleReference(Class, false);
			collector.AddCrossModuleReference(MetaClass, false);
		}

		/// <inheritdoc/>
		public override string? GetForwardDeclarations()
		{
			return $"class {Class.SourceName};";
		}

		/// <inheritdoc/>
		public override IEnumerable<UhtType> EnumerateReferencedTypes()
		{
			yield return Class;
			if (MetaClass != null)
			{
				yield return MetaClass;
			}
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			if (defaultValueReader.TryOptional("NULL") ||
				defaultValueReader.TryOptional("nullptr") ||
				(defaultValueReader.TryOptionalConstInt(out int value) && value == 0))
			{
				innerDefaultValue.Append("None");
				return true;
			}
			return false;
		}

		/// <inheritdoc/>
		public override void ValidateDeprecated()
		{
			ValidateDeprecatedClass(Class);
			ValidateDeprecatedClass(MetaClass);
		}

		/// <inheritdoc/>
		public override bool MustBeConstArgument([NotNullWhen(true)] out UhtType? errorType)
		{
			errorType = Class;
			return Class.ClassFlags.HasAnyFlags(EClassFlags.Const);
		}

		/// <inheritdoc/>
		protected override bool NeedsGCBarrierWhenPassedToFunctionImpl(UhtFunction function)
		{
			Type type = GetType();
			return type == typeof(UhtObjectProperty)
				|| (type == typeof(UhtClassProperty) && CppForm != UhtObjectCppForm.TSubclassOf);
		}

		/// <summary>
		/// Append the mangled name for all object types
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="type">Underlying type</param>
		/// <returns>Builder</returns>
		protected StringBuilder AppendVerseMangledType(StringBuilder builder, UhtClass type)
		{
			switch (CppForm)
			{
				case UhtObjectCppForm.VerseType:
				case UhtObjectCppForm.VerseCastableType:
					builder.Append(SourceName);
					break;

				case UhtObjectCppForm.VerseSubtype:
					builder.Append("subtype ").AppendVersePath(type);
					break;

				case UhtObjectCppForm.VerseCastableSubtype:
					builder.Append("castable_subtype ").AppendVersePath(type);
					break;

				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
				case UhtObjectCppForm.TNonNullPtr:
				case UhtObjectCppForm.TInterfaceInstance:
				case UhtObjectCppForm.TSubclassOf:
					builder.AppendVersePath(type);
					break;

				default:
					throw new NotImplementedException();
			}
			return builder;
		}

		/// <summary>
		/// Append the template declaration for the given type
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <returns></returns>
		/// <exception cref="NotImplementedException"></exception>
		protected StringBuilder AppendTemplateType(StringBuilder builder)
		{
			switch (CppForm)
			{
				case UhtObjectCppForm.Native:
					builder.Append(Class.SourceName).Append('*');
					break;

				case UhtObjectCppForm.TObjectPtr:
					builder.Append("TObjectPtr<").Append(Class.SourceName).Append('>');
					break;

				case UhtObjectCppForm.TNonNullPtr:
					builder.Append("TNonNullPtr<").Append(Class.SourceName).Append('>');
					break;

				case UhtObjectCppForm.TSubclassOf:
					builder.Append("TSubclassOf<").Append(MetaClass != null ? MetaClass.SourceName : "UClass").Append('>');
					break;

				case UhtObjectCppForm.VerseType:
					builder.Append("verse::type");
					break;

				case UhtObjectCppForm.VerseCastableType:
					builder.Append("verse::castable_type");
					break;

				case UhtObjectCppForm.VerseSubtype:
					builder.Append("verse::subtype<").Append(Class.SourceName).Append('>');
					break;

				case UhtObjectCppForm.VerseCastableSubtype:
					builder.Append("verse::castable_subtype<").Append(Class.SourceName).Append('>');
					break;

				case UhtObjectCppForm.TInterfaceInstance:
					builder.Append("TInterfaceInstance<").AppendClassSourceNameOrInterfaceProxyName(Class).Append('>');
					break;

				default:
					throw new NotImplementedException();
			}
			return builder;
		}

		#region Keywords
		[UhtPropertyType(Keyword = "TSubclassOf")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? SubclassOfProperty(UhtPropertyResolveArgs args)
		{
			UhtClass? metaClass = args.ParseTemplateClass();
			if (metaClass == null)
			{
				return null;
			}

			// With TSubclassOf, MetaClass is used as a class limiter.  
			return new UhtClassProperty(args.PropertySettings, UhtObjectCppForm.TSubclassOf, metaClass.Session.UClass, metaClass);
		}

		[UhtPropertyType(Keyword = "TNonNullPtr")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? TNonNullPtrType(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.TNonNullPtr, UhtTemplateObjectMode.Normal);
		}

		[UhtPropertyType(Keyword = "TObjectPtr")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? ObjectPtrProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.TObjectPtr, UhtTemplateObjectMode.Normal);
		}

		[UhtPropertyType(Keyword = "verse::type", Options = UhtPropertyTypeOptions.Simple)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseTypeProperty(UhtPropertyResolveArgs args)
		{
			return new UhtClassProperty(args.PropertySettings, UhtObjectCppForm.VerseType, args.Session.UClass, args.Session.UObject);
		}

		[UhtPropertyType(Keyword = "verse::castable_type", Options = UhtPropertyTypeOptions.Simple)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseCastableTypeProperty(UhtPropertyResolveArgs args)
		{
			return new UhtClassProperty(args.PropertySettings, UhtObjectCppForm.VerseCastableType, args.Session.UClass, args.Session.UObject);
		}

		[UhtPropertyType(Keyword = "verse::subtype")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseSubTypeProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.VerseSubtype, UhtTemplateObjectMode.Normal);
		}

		[UhtPropertyType(Keyword = "verse::castable_subtype")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseCastableSubtypeProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.VerseCastableSubtype, UhtTemplateObjectMode.Normal);
		}

		[UhtPropertyType(Keyword = "TInterfaceInstance")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? TInterfaceInstanceProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.TInterfaceInstance, UhtTemplateObjectMode.NativeInterfaceProxy);
		}

		private static UhtProperty? ObjectTypeProperty(UhtPropertyResolveArgs args, UhtObjectCppForm cppForm, UhtTemplateObjectMode templateObjectMode)
		{
			int typeStartPos = args.TokenReader.PeekToken().InputStartPos;
			UhtClass? propertyClass = args.ParseTemplateObject(templateObjectMode);
			if (propertyClass == null)
			{
				return null;
			}

			if (cppForm == UhtObjectCppForm.TObjectPtr)
			{
				args.ConditionalLogPointerUsage(args.Config.EngineObjectPtrMemberBehavior, args.Config.EnginePluginObjectPtrMemberBehavior,
					args.Config.NonEngineObjectPtrMemberBehavior, "ObjectPtr", typeStartPos, null);
			}

			switch (cppForm)
			{
				case UhtObjectCppForm.Native:
				case UhtObjectCppForm.TObjectPtr:
				case UhtObjectCppForm.TNonNullPtr:
					if (propertyClass.IsChildOf(propertyClass.Session.UClass))
					{
						// UObject specifies that there is no limiter
						return new UhtClassProperty(args.PropertySettings, cppForm, propertyClass, propertyClass.Session.UObject);
					}
					else
					{
						return new UhtObjectProperty(args.PropertySettings, cppForm, propertyClass);
					}

				case UhtObjectCppForm.TInterfaceInstance:
					return new UhtObjectProperty(args.PropertySettings, cppForm, propertyClass);

				case UhtObjectCppForm.VerseSubtype:
				case UhtObjectCppForm.VerseCastableSubtype:
					return new UhtClassProperty(args.PropertySettings, cppForm, args.Session.UClass, propertyClass);

				default:
					throw new NotImplementedException();
			}
		}
		#endregion
	}
}
