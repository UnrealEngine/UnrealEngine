// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{

	/// <summary>
	/// Suffixes contribute to different composite macros.  The disposition represents while composite macro.
	/// </summary>
	public enum UhtSuffixDisposition
	{

		/// <summary>
		/// Does not contribute to any composite macros
		/// </summary>
		None,

		/// <summary>
		/// Generally contributes to constructors and high level method declarations
		/// </summary>
		Constructor,

		/// <summary>
		/// Generally contributes to implementation declarations
		/// </summary>
		Implementation,

		/// <summary>
		/// Macros to be included in the output of the CommonGeneratedBody method
		/// </summary>
		CommonGeneratedBody,
	}

	/// <summary>
	/// Defines while suffixes are to be listed in a call to AppendDefines
	/// </summary>
	public enum UhtSuffixOutput
	{
		/// <summary>
		/// Suffixes marked as Constructor
		/// </summary>
		Constructor,

		/// <summary>
		/// Suffixes marked as Implementation
		/// </summary>
		Implementation,

		/// <summary>
		/// Suffixes marked as Implementation or Constructor
		/// </summary>
		ConstructorOrImplementation,

		/// <summary>
		/// Suffixes marked as CommonGeneratedBody
		/// </summary>
		CommonGeneratedBody,
	}

	internal record struct UhtSuffix(string Name, UhtSuffixDisposition Disposition)
	{
		public static readonly UhtSuffix CallbackWrappers = new("CALLBACK_WRAPPERS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix SparseData = new("SPARSE_DATA", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix SparseDataPropertyAccessors = new("SPARSE_DATA_PROPERTY_ACCESSORS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix RpcWrappers = new("RPC_WRAPPERS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix RpcWrappersNoPureDecls = new("RPC_WRAPPERS_NO_PURE_DECLS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix VerseNativeCallableWrappers = new("VERSE_NATIVE_CALLABLE_WRAPPERS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix Accessors = new("ACCESSORS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix ArchiveSerializer = new("ARCHIVESERIALIZER", UhtSuffixDisposition.CommonGeneratedBody);
		public static readonly UhtSuffix StandardConstructors = new("STANDARD_CONSTRUCTORS", UhtSuffixDisposition.Constructor);
		public static readonly UhtSuffix EnhancedConstructors = new("ENHANCED_CONSTRUCTORS", UhtSuffixDisposition.Constructor);
		public static readonly UhtSuffix GeneratedBody = new("GENERATED_BODY", UhtSuffixDisposition.None);
		public static readonly UhtSuffix GeneratedBodyLegacy = new("GENERATED_BODY_LEGACY", UhtSuffixDisposition.None);
		public static readonly UhtSuffix GeneratedUInterfaceBody = new("GENERATED_UINTERFACE_BODY()", UhtSuffixDisposition.Constructor);
		public static readonly UhtSuffix FieldNotify = new("FIELDNOTIFY", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix InClass = new("INCLASS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix InClassNoPureDecls = new("INCLASS_NO_PURE_DECLS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix InClassIInterface = new("INCLASS_IINTERFACE", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix InClassIInterfaceNoPureDecls = new("INCLASS_IINTERFACE_NO_PURE_DECLS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix Prolog = new("PROLOG", UhtSuffixDisposition.None);
		public static readonly UhtSuffix AutoGettersSetters = new("AUTOGETTERSETTER_DECLS", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix VInterfaces = new("VINTERFACES", UhtSuffixDisposition.Implementation);
		public static readonly UhtSuffix Properties = new("PROPERTIES", UhtSuffixDisposition.Constructor);
	}

	/// <summary>
	/// Creates a more complex preprocessor conditional block based on define scope.  
	/// Supports #else and #elif blocks via the Set method.
	/// </summary>
	internal struct UhtPreprocessorConditionalBlock : IDisposable
	{
		private readonly StringBuilder _builder;
		private UhtDefineScope _current = UhtDefineScope.None;
		private bool _open = false;

		public UhtPreprocessorConditionalBlock(StringBuilder builder, UhtDefineScope initialState)
		{
			_builder = builder;
			Set(initialState);
		}

		/// <summary>
		/// Change the define scope to the new provided one using #endif and #if 
		/// </summary>
		/// <param name="defineScope"></param>
		public void Set(UhtDefineScope defineScope)
		{
			if (defineScope == UhtDefineScope.Invalid)
			{
				defineScope = UhtDefineScope.None;
			}
			if (_current == defineScope)
			{
				return;
			}
			_builder.Append($"{_current.EndIfPreprocessor}");
			if (defineScope != UhtDefineScope.None)
			{
				_builder.Append($"{defineScope.IfPreprocessor}");
				_open = true;
			}
			else
			{
				_open = false;
			}
			_current = defineScope;
		}

		/// <summary>
		/// Change the define scope to the new provided.
		/// None -> Scope X uses #if
		/// Scope X -> None uses #else
		/// Scope X -> Scope Y uses #elif
		/// </summary>
		/// <param name="defineScope"></param>
		public void SetElse(UhtDefineScope defineScope)
		{
			if (defineScope == UhtDefineScope.Invalid)
			{
				defineScope = UhtDefineScope.None;
			}
			if (_current == defineScope)
			{
				return;
			}
			if (_current == UhtDefineScope.None)
			{
				_builder.Append($"{defineScope.IfPreprocessor}");
			}
			else if (defineScope == UhtDefineScope.None)
			{
				_builder.Append($"{_current.ElsePreprocessor}");
			}
			else
			{
				_builder.Append($"{defineScope.ElseIfPreprocessor}");
			}

			_current = defineScope;
			_open = true;
		}

		public void Dispose()
		{
			if (_open)
			{
				_builder.AppendLine("#endif");
				_open = false;
			}
		}
	}

	/// <summary>
	/// Utility class to wrap blocks of generated code in #if/#endif for a literal string conditionally.
	/// i.e. used to conditionally wrap code in #if UE_WITH_CONSTINIT_UOBJECT depending on the value of 
	/// Session.IsUsingMultipleCompiledInObjectFormats
	/// </summary>
	internal struct UhtPreprocessorSimpleConditionalBlock : IDisposable
	{
		private readonly StringBuilder _builder;
		private readonly string _macroName;
		private bool _enabled;

		public UhtPreprocessorSimpleConditionalBlock(StringBuilder builder, string macroName, bool isEnabled)
		{
			_builder = builder;
			_macroName = macroName;
			_enabled = isEnabled;
			if (isEnabled)
			{
				_builder.Append($"#if {_macroName}\r\n");
			}
		}

		public void Dispose()
		{
			if (_enabled)
			{
				_builder.Append($"#endif // {_macroName}\r\n");
				_enabled = false;
			}
		}
	}

	/// <summary>
	/// Creates a #define intended to later be used by macros such as GENERATED_BODY
	/// </summary>
	internal readonly struct UhtPreprocessorDefine : IDisposable
	{
		private readonly StringBuilder _builder;
		private readonly int _startingLength;

		public UhtPreprocessorDefine(StringBuilder builder, string macroName)
		{
			builder.Append($"#define {macroName} \\\r\n");
			_builder = builder;
			_startingLength = builder.Length;
		}

		public void Dispose()
		{
			int finalLength = _builder.Length;
			if (finalLength < 4 ||
				_builder[finalLength - 4] != ' ' ||
				_builder[finalLength - 3] != '\\' ||
				_builder[finalLength - 2] != '\r' ||
				_builder[finalLength - 1] != '\n')
			{
				throw new UhtException("Macro line must end in ' \\\\\\r\\n'");
			}

			_builder.Length -= 4;
			if (finalLength == _startingLength)
			{
				_builder.Append("\r\n");
			}
			else
			{
				_builder.Append("\r\n\r\n\r\n");
			}
		}
	}

	internal class UhtPreprocessorDefineFactory(string fileID)
	{

		public string FileID { get; } = fileID;

		private readonly Dictionary<int, List<UhtSuffix>> _dictionary = [];

		public UhtPreprocessorDefine Make(StringBuilder builder, int lineNumber, UhtSuffix suffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
		{
			return MakeInternal(builder, lineNumber, suffix, defineScope, includeSuffix, true);
		}

		public UhtPreprocessorDefine Make(StringBuilder builder, UhtType type, UhtSuffix suffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
		{
			return MakeInternal(builder, GetMacroLineNumber(type), suffix, defineScope, includeSuffix, true);
		}

		public static string MakeMacroName(string fileID, int lineNumber, UhtSuffix suffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = false)
			=> $"{fileID}_{lineNumber}_{suffix.Name}{GetScopeSuffix(includeSuffix ? defineScope : UhtDefineScope.None)}";

		private UhtPreprocessorDefine MakeInternal(StringBuilder builder, int lineNumber, UhtSuffix suffix, UhtDefineScope defineScope, bool includeSuffix, bool add)
		{
			string macroName = MakeMacroName(FileID, lineNumber, suffix, defineScope, includeSuffix);
			if (add && suffix.Disposition != UhtSuffixDisposition.None)
			{
				ref List<UhtSuffix>? list = ref CollectionsMarshal.GetValueRefOrAddDefault(_dictionary, lineNumber, out bool _);
				list ??= [];
				if (!list.Exists(x => x.Name == macroName && x.Disposition == suffix.Disposition))
				{
					list.Add(new(macroName, suffix.Disposition));
				}
			}
			return new(builder, macroName);
		}

		public void AppendDefines(StringBuilder builder, int lineNumber, UhtSuffixOutput dispositions)
		{
			if (_dictionary.TryGetValue(lineNumber, out List<UhtSuffix>? defines))
			{
				foreach (UhtSuffix macro in defines)
				{
					bool output = (dispositions, macro.Disposition) switch
					{
						(UhtSuffixOutput.Constructor, UhtSuffixDisposition.Constructor) => true,
						(UhtSuffixOutput.Implementation, UhtSuffixDisposition.Implementation) => true,
						(UhtSuffixOutput.ConstructorOrImplementation, UhtSuffixDisposition.Constructor) => true,
						(UhtSuffixOutput.ConstructorOrImplementation, UhtSuffixDisposition.Implementation) => true,
						(UhtSuffixOutput.CommonGeneratedBody, UhtSuffixDisposition.CommonGeneratedBody) => true,
						(_, _) => false,
					};
					if (output)
					{
						builder.Append($"\t{macro.Name} \\\r\n");
					}
				}
			}
		}

		public void AppendDefines(StringBuilder builder, UhtType type, UhtSuffixOutput dispositions)
		{
			AppendDefines(builder, GetMacroLineNumber(type), dispositions);
		}

		private static int GetMacroLineNumber(UhtType type)
		{
			return type switch
			{
				UhtClass classObj => classObj.GeneratedBodyLineNumber,
				UhtScriptStruct scriptStruct => scriptStruct.MacroDeclaredLineNumber,
				UhtPartial partial => partial.MacroDeclaredLineNumber,
				UhtFunction function => function.MacroLineNumber,
				_ => throw new UhtException(type, "Can not use given type to create a macro"),
			};
		}

		private static string GetScopeSuffix(UhtDefineScope defineScope)
		{
			return defineScope switch
			{
				UhtDefineScope.None => "",
				UhtDefineScope.EditorOnlyData => "_EOD",
				UhtDefineScope.Editor => "_EDITOR",
				UhtDefineScope.Tests => "_TESTS",
				UhtDefineScope.VerseVM => "_VM",
				UhtDefineScope.VerseBPVM => "_BPVM",
				_ => $"_{(int)defineScope}",
			};
		}
	}

	internal static class UhtCodeGenerationCompiledInObjectFormat
	{
		extension(StringBuilder builder)
		{

			public StringBuilder AppendCompiledInObjectFormatGuard(UhtSession session)
			{
				if (!session.IsUsingMultipleCompiledInObjectFormats)
				{
					if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.ConstInit))
					{
						builder.AppendLine("static_assert(UE_WITH_CONSTINIT_UOBJECT, \"This generated code can only be compiled with UE_WITH_CONSTINIT_UOBJECT\");");
					}
					if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.Params))
					{
						builder.AppendLine("static_assert(!UE_WITH_CONSTINIT_UOBJECT, \"This generated code can only be compiled with !UE_WITH_CONSTINIT_UOBJECT\");");
					}
				}
				return builder;
			}

			/// <summary>
			/// Append a const init block if enabled
			/// </summary>
			/// <param name="session">Running session</param>
			/// <param name="action">Invoked to populate body</param>
			/// <returns>Builder</returns>
			public StringBuilder AppendConstInitBlock(UhtSession session, Action action)
			{
				if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.ConstInit))
				{
					using UhtPreprocessorSimpleConditionalBlock block = new(builder, "UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
					action();
				}
				return builder;
			}

			/// <summary>
			/// Append a params block if enabled
			/// </summary>
			/// <param name="session">Running session</param>
			/// <param name="action">Invoked to populate body</param>
			/// <returns>Builder</returns>
			public StringBuilder AppendParamsBlock(UhtSession session, Action action)
			{
				if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.Params))
				{
					using UhtPreprocessorSimpleConditionalBlock block = new(builder, "!UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
					action();
				}
				return builder;
			}
		}
	}
}
