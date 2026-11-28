// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Series of flags not part of the engine's field flags that affect code generation or verification
	/// </summary>
	[Flags]
	[EpicFlags]
	public enum UhtFieldExportFlags : int
	{

		/// <summary>
		/// No export flags
		/// </summary>
		None = 0,

		/// <summary>
		/// Do not generate an alias in the verse namespace
		/// </summary>
		NoVerseAlias = 1 << 0,

		/// <summary>
		/// Field is a verse field
		/// </summary>
		VerseField = 1 << 1,
	}

	/// <summary>
	/// Controls how the verse name is appended to the builder
	/// </summary>
	public enum UhtVerseNameMode
	{
		/// <summary>
		/// Default mode (using '_' to separate modules)
		/// </summary>
		UnqualifiedWithUnderscores,

		/// <summary>
		/// Default mode (using '/' to separate modules)
		/// </summary>
		UnqualifiedWithSlashes,

		/// <summary>
		/// Fully qualified mode (using '_' to separate modules)
		/// </summary>
		QualifiedWithUnderscores,

		/// <summary>
		/// Fully qualified mode (using '/' to separate modules)
		/// </summary>
		QualifiedWithSlashes,

		/// <summary>
		/// Used to generate the name but not including the package (using '/' to separate modules)
		/// </summary>
		PackageRelativeWithSlashes,

		/// <summary>
		/// The type is encoded as a scope including the name.
		/// </summary>
		AsScopeWithSlashes,
	}

	/// <summary>
	/// Extension methods for UhtVerseNameMode
	/// </summary>
	public static class UhtVerseNameModeExtensions
	{
#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtVerseNameMode verseNameMode)
#pragma warning restore CA1034 // Nested types should not be visible
		{
			/// <summary>
			/// Return true if the name mode is generating a qualified name
			/// </summary>
			public bool IsQualified => verseNameMode == UhtVerseNameMode.QualifiedWithUnderscores || verseNameMode == UhtVerseNameMode.QualifiedWithSlashes;

			/// <summary>
			/// True if the verse path should be included when formatting the scope
			/// </summary>
			public bool IncludeVersePath => verseNameMode != UhtVerseNameMode.PackageRelativeWithSlashes;

			/// <summary>
			/// If true, use underscores as verse module separators.  Otherwise, slashes will be used.
			/// </summary>
			public bool UseUnderscores => verseNameMode == UhtVerseNameMode.UnqualifiedWithUnderscores || verseNameMode == UhtVerseNameMode.QualifiedWithUnderscores;
		}
	}

	/// <summary>
	/// Represents a UField
	/// </summary>
	[UhtEngineClass]
	public abstract partial class UhtField : UhtObject
	{
		private string? _verseModuleWithSlashes = null;
		private string? _verseModuleWithUnderscores = null;

		/// <inheritdoc/>
		public override string EngineClassName => "Field";

		/// <summary>
		/// UHT only field flags
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtFieldExportFlags FieldExportFlags { get; set; } = UhtFieldExportFlags.None;

		/// <summary>
		/// Name of the module containing the type with '/' as a separator
		/// </summary>
		[UhtElement]
		public string? VerseModuleWithSlashes
		{
			get => _verseModuleWithSlashes;
			set
			{
				_verseModuleWithSlashes = value?.Replace('_', '/');
				_verseModuleWithUnderscores = value?.Replace('/', '_');
			}
		}

		/// <summary>
		/// Name of the module containing the type with '_' as a separator
		/// </summary>
		public string? VerseModuleWithUnderscores
		{
			get => _verseModuleWithUnderscores;
			set
			{
				_verseModuleWithSlashes = value?.Replace('_', '/');
				_verseModuleWithUnderscores = value?.Replace('/', '_');
			}
		}

		/// <summary>
		/// Associated verse type of the field.  If IsVerseField is true, then this value must be set after we resolve verse types
		/// </summary>
		public UhtVerseType? VerseType { get; set; } = null;

		/// <summary>
		/// Cased name of the verse field
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1721:Property names should not match get methods", Justification = "GetVerseName formats the name for a naming mode, while this is the declared name")]
		[UhtElement]
		public string? VerseName { get; set; } = null;

		/// <summary>
		/// Returns true if field is a verse element
		/// </summary>
		public bool IsVerseField => FieldExportFlags.HasAnyFlags(UhtFieldExportFlags.VerseField);

		/// <summary>
		/// Namespace where the field was defined
		/// </summary>
		[UhtElement]
		public UhtNamespace Namespace { get; set; }

		/// <summary>
		/// Construct a new field
		/// </summary>
		/// <param name="headerFile">Header file being parsed</param>
		/// <param name="namespaceObj">Namespace where the field was defined</param>
		/// <param name="outer">Outer object</param>
		/// <param name="lineNumber">Line number of declaration</param>
		protected UhtField(UhtHeaderFile headerFile, UhtNamespace namespaceObj, UhtType outer, int lineNumber) : base(headerFile, outer, lineNumber)
		{
			Namespace = namespaceObj;
		}

		/// <summary>
		/// Return the scope and name of the verse type (scope:)name
		/// </summary>
		/// <param name="mode">Controls how the name is generated</param>
		/// <returns></returns>
		public string GetVerseScopeAndName(UhtVerseNameMode mode)
		{
			StringBuilder builder = new();
			AppendVerseScopeAndName(builder, mode);
			return builder.ToString();
		}

		/// <summary>
		/// Return the encoded verse scope and name of the field
		/// </summary>
		/// <param name="mode">Controls how the name is generated</param>
		/// <returns></returns>
		public string GetEncodedVerseScopeAndName(UhtVerseNameMode mode)
		{
			StringBuilder builder = new();
			AppendVerseScopeAndName(builder, mode);
			return builder.ToString().EncodeVerseName();
		}

		/// <summary>
		/// Return the verse scope of the field
		/// </summary>
		/// <param name="mode">Controls how the name is generated</param>
		/// <returns></returns>
		public string GetVerseScope(UhtVerseNameMode mode)
		{
			StringBuilder builder = new();
			AppendVerseScope(builder, mode);
			return builder.ToString();
		}

		/// <summary>
		/// Return the verse name of the field
		/// </summary>
		/// <param name="mode">Controls how the name is generated</param>
		/// <returns></returns>
		public string GetVerseName(UhtVerseNameMode mode)
		{
			StringBuilder builder = new();
			AppendVerseName(builder, mode);
			return builder.ToString();
		}

		/// <summary>
		/// Append the scope and name of the verse type (scope:)name
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="mode">Controls how the name is generated</param>
		public virtual void AppendVerseScopeAndName(StringBuilder builder, UhtVerseNameMode mode)
		{
			switch (mode)
			{
				case UhtVerseNameMode.UnqualifiedWithUnderscores:
				case UhtVerseNameMode.UnqualifiedWithSlashes:
				case UhtVerseNameMode.QualifiedWithUnderscores:
				case UhtVerseNameMode.QualifiedWithSlashes:
					builder.Append('(');
					AppendVerseScope(builder, mode);
					builder.Append(":)");
					AppendVerseName(builder, mode);
					break;

				case UhtVerseNameMode.PackageRelativeWithSlashes:
					{
						int length = builder.Length;
						AppendVerseScope(builder, mode);
						if (builder.Length != length)
						{
							builder.Append('/');
						}
					}
					AppendVerseName(builder, mode);
					break;

				case UhtVerseNameMode.AsScopeWithSlashes:
					builder.Append('(');
					AppendVerseScope(builder, mode);
					builder.Append('/');
					AppendVerseName(builder, mode);
					builder.Append(":)");
					break;

				default:
					throw new UhtIceException("Unexpected value for UhtVerseNameMode");
			}
		}

		/// <summary>
		/// Append the verse scope part to the given builder
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="mode">Controls how the name is generated</param>
		public void AppendVerseScope(StringBuilder builder, UhtVerseNameMode mode)
		{
			AppendVerseScopeInternal(builder, mode, true);
		}

		/// <summary>
		/// Append the verse scope to the given builder
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="mode">Controls how the name is generated</param>
		/// <param name="isTopLevel">If true, this is the type that initiated the verse scope</param>
		/// <exception cref="UhtException"></exception>
		private void AppendVerseScopeInternal(StringBuilder builder, UhtVerseNameMode mode, bool isTopLevel)
		{
			// When the field is bound to a Verse definition, the scope comes from the definition.  This includes UE types imported
			// with @import_as("/Script/..."), which aren't Verse fields.
			if (VerseType != null)
			{
				AppendVerseDefinitionScope(builder, VerseType, mode);
				AppendVerseMyScope(builder, mode, isTopLevel);
				return;
			}

			if (!IsVerseField)
			{
				throw new UhtException(this, "Attempt to write the Verse name on a field that isn't part of Verse");
			}
			if (Outer is UhtField outerField)
			{
				outerField.AppendVerseScopeInternal(builder, mode, false);
			}
			else
			{
				string? modulePath = mode.UseUnderscores ? VerseModuleWithUnderscores : VerseModuleWithSlashes;
				if (mode.IncludeVersePath)
				{
					builder.Append(Module.Module.VersePath);
					if (!String.IsNullOrEmpty(modulePath))
					{
						builder.Append('/');
						builder.Append(modulePath);
					}
				}
				else
				{
					builder.Append(modulePath);
				}
			}
			AppendVerseMyScope(builder, mode, isTopLevel);
		}

		/// <summary>
		/// Append the scope of a field bound to a Verse definition.  Like the scope generated from the C++ outers and
		/// VerseModuleWithSlashes (which UhtVerseType.BindToUEType sets to the path of the definition), this is the Verse path of
		/// the definition's module followed by the path of the definition's outer definitions, including the package modules
		/// but not the root module.  The modules are separated by '_' when the mode uses underscores.
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="verseType">Verse definition bound to the field</param>
		/// <param name="mode">Controls how the name is generated</param>
		private static void AppendVerseDefinitionScope(StringBuilder builder, UhtVerseType verseType, UhtVerseNameMode mode)
		{
			string modulePath = mode.UseUnderscores ? verseType.PathWithUnderscores : verseType.PathWithSlashes;
			if (mode.IncludeVersePath)
			{
				builder.Append(verseType.Module.Module.VersePath);
				if (!String.IsNullOrEmpty(modulePath))
				{
					builder.Append('/');
					builder.Append(modulePath);
				}
			}
			else
			{
				builder.Append(modulePath);
			}
		}

		/// <summary>
		/// The Verse name of the field.  When the field is bound to a Verse definition (VerseType), this is the name of the
		/// definition.  Otherwise, it is VerseName.
		/// </summary>
		protected string? VerseDefinitionName => VerseType != null ? VerseType.Name : VerseName;

		/// <summary>
		/// Helper method that appends only this path contribution to the verse path.
		/// </summary>
		/// <param name="builder"></param>
		/// <param name="mode">Controls how the name is generated</param>
		/// <param name="isTopLevel">If true, this is the type that initiated the verse path</param>
		protected virtual void AppendVerseMyScope(StringBuilder builder, UhtVerseNameMode mode, bool isTopLevel)
		{
			if (!isTopLevel)
			{
				builder.Append('/').Append(VerseDefinitionName);
			}
		}

		/// <summary>
		/// Helper method that appends only this instance contribution to the verse path.
		/// </summary>
		/// <param name="builder"></param>
		/// <param name="mode">Controls how the name is generated</param>
		protected virtual void AppendVerseName(StringBuilder builder, UhtVerseNameMode mode)
		{
			builder.Append(VerseDefinitionName);
		}

		/// <summary>
		/// Append the field's forward declaration
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <returns>Builder</returns>
		public virtual StringBuilder AppendForwardDeclaration(StringBuilder builder)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public override void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			base.CollectHeaders(headers, mode);

			if (IsVerseField)
			{
				headers.VerseCodeGen = true;
			}
		}

		/// <inheritdoc/>
		protected override UhtValidationOptions Validate(UhtValidationOptions options)
		{
			options = base.Validate(options);

			// If this is a verse field, make sure certain types have the verse type set
			// Tuple structures are created from Verse tuples and don't have a Verse type
			bool isVerseTuple = this is UhtScriptStruct scriptStruct && scriptStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VerseTuple);
			if (Module.EnableVerseParser && IsVerseField && VerseType == null && EngineType.NeedsVerseType && !isVerseTuple)
			{
				this.LogError($"Type definition \"{SourceName}\" is marked as being a Verse type but no definitions were found in the Verse source");
			}
			return options;
		}
	}

	/// <summary>
	/// Helper extension methods for fields
	/// </summary>
	static class UhtFieldStringBuilderExtensions
	{
		extension (StringBuilder builder)
		{
			/// <summary>
			/// Append the scope and name of the verse type (scope:)name
			/// </summary>
			/// <param name="fieldObj">Field to serialize</param>
			/// <param name="mode">Controls the type of string generated</param>
			/// <returns>Builder</returns>
			public StringBuilder AppendVerseScopeAndName(UhtField fieldObj, UhtVerseNameMode mode)
			{
				fieldObj.AppendVerseScopeAndName(builder, mode);
				return builder;
			}

			/// <summary>
			/// Append the fields forward declaration
			/// </summary>
			/// <param name="fieldObj">Field in question</param>
			/// <returns>Builder</returns>
			public StringBuilder AppendForwardDeclaration(UhtField fieldObj)
			{
				return fieldObj.AppendForwardDeclaration(builder);
			}
		}
	}
}
