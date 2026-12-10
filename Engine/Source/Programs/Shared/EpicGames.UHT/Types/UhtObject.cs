// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// Represents a UObject in the engine
	/// </summary>
	[UhtEngineClass(Name = "Object")]
	public abstract partial class UhtObject : UhtType
	{

		/// <summary>
		/// Internal object flags.
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		public EInternalObjectFlags InternalObjectFlags { get; set; } = EInternalObjectFlags.None;

		/// <summary>
		/// Unique index of the object
		/// </summary>
		[JsonIgnore]
		public int ObjectTypeIndex { get; internal set; }

		/// <summary>
		/// Index that can be used to sort a list of objects.  Not set until before bases are resolved.
		/// </summary>
		[JsonIgnore]
		public int ObjectSortIndex { get; set; } = 0;

		/// <summary>
		/// Linkable top-level objects per packages should be in a specific order to simplify codegen and runtime initialization
		/// </summary>
		public int LinkOrder => this switch
		{
			UhtClass => 0,
			UhtScriptStruct => 1,
			UhtEnum => 2,
			_ => 3,
		};

		/// <inheritdoc/>
		public override string EngineClassName => "Object";

		/// <summary>
		/// Construct a new instance of the object
		/// </summary>
		/// <param name="module">Owning module</param>
		protected UhtObject(UhtModule module) : base(module)
		{
			ObjectTypeIndex = Session.GetNextObjectTypeIndex();
		}

		/// <summary>
		/// Construct a new instance of the object
		/// </summary>
		/// <param name="headerFile">Header file being compiled</param>
		/// <param name="outer">Outer object</param>
		/// <param name="lineNumber">Line number where object is defined</param>
		protected UhtObject(UhtHeaderFile headerFile, UhtType outer, int lineNumber) : base(headerFile, outer, lineNumber)
		{
			ObjectTypeIndex = Session.GetNextObjectTypeIndex();
		}

		#region Input cache support methods
		[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "This method is referenced by generated code")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "This method is referenced by generated code")]
		private void OnCacheReadBegin(UhtInputCacheReader reader)
		{
			ObjectTypeIndex = Session.GetNextObjectTypeIndex();
		}
		#endregion

	}
}
