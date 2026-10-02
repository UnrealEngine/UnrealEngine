// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	class UhtTypeInfo
	{
		/// <summary>
		/// Factory object associated with the code generation
		/// </summary>
		public IUhtExportFactory Factory { get; init; }

		/// <summary>
		/// Session associated with this run
		/// </summary>
		public UhtSession Session => Factory.Session;

		public struct HeaderInfo
		{
			public string IncludePath { get; set; }
			public IoHash BodyHash { get; set; }
			public UhtHeaders Headers { get; set; }
		}
		public HeaderInfo[] Headers { get; internal set; }

		public struct ObjectInfo
		{
			public IoHash Hash { get; set; }
		}
		public ObjectInfo[] Objects { get; internal set; }

		public struct ModuleInfo
		{
			public IReadOnlyDictionary<UhtModule, int> ReferencedModules { get; set; }
			public IReadOnlyDictionary<UhtObject, int> LinkableObjects { get; set; }
			public UhtHeaders AnonymousHeaders { get; set; }
		}
		public ModuleInfo[] Modules { get; internal set; }

		public UhtTypeInfo(IUhtExportFactory factory)
		{
			Factory = factory;
			Headers = new HeaderInfo[Factory.Session.HeaderFileTypeCount];
			Objects = new ObjectInfo[Factory.Session.ObjectTypeCount];
			Modules = new ModuleInfo[Factory.Session.Manifest!.Modules.Count];

			// Perform some startup initialization to compute things we need over and over again
			if (Session.GoWide)
			{
				Parallel.ForEach(Session.Modules, module =>
				{
					InitModuleInfo(module);
				});
			}
			else
			{
				foreach (UhtModule module in Session.Modules)
				{
					InitModuleInfo(module);
				}
			}
		}

		#region Information initialization
		private void InitModuleInfo(UhtModule module)
		{
			ref ModuleInfo moduleInfo = ref Modules[module.ModuleIndex];
			moduleInfo.ReferencedModules = module
				.SortedReferencedModules
				.Select((module, index) => (module, index))
				.ToDictionary();

			// Top-level objects, excluding those with alternate objects (native interface objects)
			moduleInfo.LinkableObjects = module.Packages.SelectMany(p => p.Children.OfType<UhtObject>().Where(o => o.EngineType != UhtEngineType.NativeInterface && o is not UhtPartial))
				// Objects whose outer is not a package but which need to be registered
				.Concat(module.Headers.SelectMany(h => h.References.Singletons).Where(o => o.Package != o.Outer))
				.OrderBy(o => (o.LinkOrder, o.SourceName, o.Outer!.SourceName))
				.Select((obj, index) => (obj, index))
				.ToDictionary();

			foreach (UhtHeaderFile headerFile in module.Headers)
			{
				InitHeaderInfo(headerFile);
			}

			// Collect the header information
			moduleInfo.AnonymousHeaders = new();
			foreach (UhtType exportedType in module.AnonymousReferences.ExportTypes)
			{
				exportedType.CollectHeaders(moduleInfo.AnonymousHeaders, UhtPropertyHeaderMode.None);
			}
		}

		private void InitHeaderInfo(UhtHeaderFile headerFile)
		{
			ref HeaderInfo headerInfo = ref Headers[headerFile.HeaderFileTypeIndex];
			headerInfo.Headers = new();

			// Find the shortest matching relative path
			headerInfo.IncludePath = Factory.GetModuleShortestIncludePath(headerFile.Module, headerFile.FilePath);

			// Collect the header information
			foreach (UhtType exportedType in headerFile.References.ExportTypes)
			{
				exportedType.CollectHeaders(headerInfo.Headers, UhtPropertyHeaderMode.None);
			}
		}
		#endregion
	}

	/// <summary>
	/// The object linker is just a combination of a module and the type information.
	/// The module is required for the implementation of IUhtObjectLinker
	/// </summary>
	readonly record struct UhtObjectLinker : IUhtObjectLinker
	{
		private readonly UhtHeaderFile? _headerFile;

		/// <summary>
		/// Construct a new instance
		/// </summary>
		/// <param name="typeInfo">Gathered type information about all the types</param>
		/// <param name="module">Current module being linked</param>
		/// <param name="headerFile">Optional header being processed</param>
		public UhtObjectLinker(UhtTypeInfo typeInfo, UhtModule module, UhtHeaderFile? headerFile = null)
		{
			TypeInfo = typeInfo;
			Module = module;
			_headerFile = headerFile;
		}

		/// <summary>
		/// Type information
		/// </summary>
		public readonly UhtTypeInfo TypeInfo;

		/// <summary>
		/// Module being generated
		/// </summary>
		public readonly UhtModule Module;

		/// <summary>
		/// Factory object associated with the code generation
		/// </summary>
		public readonly IUhtExportFactory Factory => TypeInfo.Factory;

		/// <summary>
		/// Session associated with this run
		/// </summary>
		public readonly UhtSession Session => TypeInfo.Session;

		/// <summary>
		/// The header file being processed
		/// </summary>
		public readonly UhtHeaderFile HeaderFile => _headerFile ?? throw new UhtIceException("Attempt to access the header when null");

		/// <inheritdoc/>
		public readonly bool IsCrossModuleRef(UhtObject obj) => obj.Module != Module;

		/// <inheritdoc/>
		public readonly int GetModuleIndex(UhtModule otherModule)
		{
			ref UhtTypeInfo.ModuleInfo moduleInfo = ref TypeInfo.Modules[Module.ModuleIndex];
			if (moduleInfo.ReferencedModules == null)
			{
				throw new UhtIceException("Cannot link modules since link indices have not been established");
			}
			if (moduleInfo.ReferencedModules.TryGetValue(otherModule, out int value))
			{
				return value;
			}
			else
			{
				throw new UhtIceException($"Module {otherModule.ShortName} was not discovered by reference collection from module {Module.ShortName}, so objects in it cannot be linked");
			}
		}

		/// <inheritdoc/>
		public readonly int GetObjectIndex(UhtObject obj)
		{
			ref UhtTypeInfo.ModuleInfo moduleInfo = ref TypeInfo.Modules[obj.Module.ModuleIndex];
			if (moduleInfo.LinkableObjects == null)
			{
				throw new UhtIceException("Cannot link modules since link indices have not been established");
			}
			if (moduleInfo.LinkableObjects.TryGetValue(obj, out int value))
			{
				return value;
			}
			else
			{
				throw new UhtIceException($"Object {obj.FullName} is not linkable from module {obj.Module.ShortName}");
			}
		}
	}
}
