// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.Core;
using EpicGames.UHT.Parsers;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// Base class for all types that contain properties and functions.
	/// Also support the ability to specifier super class and base classes
	/// </summary>
	[UhtEngineClass(Name = "Struct")]
	public abstract partial class UhtStruct : UhtField
	{
		private static readonly List<UhtProperty> s_emptyPropertyList = [];
		private static readonly List<UhtFunction> s_emptyFunctionList = [];
		private readonly UhtTypeTable<UhtTypeRef, UhtType> _sourceNameTable = new();
		private readonly UhtTypeTable<UhtTypeRef, UhtType> _engineNameTable = new();
		private List<UhtProperty>? _properties = null;
		private List<UhtFunction>? _functions = null;

		/// <summary>
		/// Generated code version of the type.  Set via specifiers
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public EGeneratedCodeVersion GeneratedCodeVersion { get; set; } = EGeneratedCodeVersion.None;

		/// <summary>
		/// Return a collection of children that are properties
		/// </summary>
		[JsonIgnore]
		public IReadOnlyList<UhtProperty> Properties => _properties ?? s_emptyPropertyList;

		/// <summary>
		/// Return a collection of children that are functions
		/// </summary>
		[JsonIgnore]
		public IReadOnlyList<UhtFunction> Functions => _functions ?? s_emptyFunctionList;

		/// <inheritdoc/>
		[JsonIgnore]
		public virtual string EngineNamePrefix => "F";

		/// <inheritdoc/>
		public override string EngineClassName => IsVerseField ? "VerseStruct" : "Struct";

		/// <summary>
		/// Super type
		/// </summary>
		[JsonConverter(typeof(UhtNullableTypeSourceNameJsonConverter<UhtStruct>))]
		public UhtStruct? Super { get; set; } = null;

		/// <summary>
		/// Base types
		/// </summary>
		[JsonConverter(typeof(UhtTypeReadOnlyListSourceNameJsonConverter<UhtStruct>))]
		public IReadOnlyList<UhtStruct> Bases => _bases ?? s_emptyBases;

		/// <summary>
		/// Super identifier
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public UhtTokenList SuperIdentifier { get; set; } = new();

		/// <summary>
		/// Base identifiers
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The parser assigns the list it collects, and it stays null when there is none")]
		public List<UhtTokenList>? BaseIdentifiers { get; set; } = null;

		/// <summary>
		/// Super struct type
		/// </summary>
		[JsonIgnore]
		public UhtStruct? SuperStruct => Super;

		/// <summary>
		/// Super struct type for inheritance, i.e. functions do not inherit properties from their Super
		/// </summary>
		[JsonIgnore]
		public virtual UhtStruct? InheritanceSuperStruct => Super;

		/// <summary>
		/// For classes, struct type for sparse class data shared between all instances
		/// </summary>
		public UhtScriptStruct? SparseClassDataStruct { get; set; }

		/// <summary>
		/// Stack used to test to see if we are recursing in a ScanForInstanceReferenced call
		/// </summary>
		private static readonly ThreadLocal<List<UhtType>> s_scanForInstanceReferencedStack = new(() =>
		{
			return [];
		});

		/// <summary>
		/// Construct a new instance
		/// </summary>
		/// <param name="headerFile">Header file being parsed</param>
		/// <param name="namespaceObj">Namespace where the field was defined</param>
		/// <param name="outer">Outer type</param>
		/// <param name="lineNumber">Line number where definition begins</param>
		protected UhtStruct(UhtHeaderFile headerFile, UhtNamespace namespaceObj, UhtType outer, int lineNumber) : base(headerFile, namespaceObj, outer, lineNumber)
		{
		}

		#region Input cache support methods
		[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "This method is referenced by generated code")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "This method is referenced by generated code")]
		private void OnCacheReadEnd(UhtInputCacheReader reader)
		{
			foreach (UhtType child in Children)
			{
				AddChildToLists(child);
			}
		}
		#endregion

		/// <inheritdoc/>
		public override void AddChild(UhtType child)
		{
			base.AddChild(child);
			AddChildToLists(child);
		}

		/// <inheritdoc/>
		public override void RemoveChildAt(int index)
		{
			UhtType type = Children[index];
			base.RemoveChildAt(index);
			if (type is UhtProperty property)
			{
				_properties?.Remove(property);
			}
			else if (type is UhtFunction function)
			{
				_functions?.Remove(function);
			}
		}

		/// <inheritdoc/>
		public override void ClearChildren()
		{
			base.ClearChildren();
			_properties = null;
			_functions = null;
		}

		/// <summary>
		/// Add the given child to the property or function list.  This is done for performance reasons.
		/// </summary>
		/// <param name="child"></param>
		private void AddChildToLists(UhtType child)
		{
			if (child is UhtProperty property)
			{
				_properties ??= [];
				_properties.Add(property);

				// Cloned properties are added when the destination class complete property resolution.
				// 1) This is the only time Cloned flag should ever be set
				// 2) The name of the property can not change.  At this point in the process that indices tables
				//	  are read only.
				if (property.IsAutoGenerated)
				{
					// ATM - a zero index can be generated from verse types being added.
					// Switching the to a shared name table and adding the name during the
					// symbol table populating phase will resolve this issue.
					int sourceNameIndex = Session.SourceSymbolTable.FindName(property.SourceName);
					if (sourceNameIndex != 0)
					{
						_sourceNameTable.Add(property.ToTypeRef(), sourceNameIndex);
					}

					int engineNameIndex = Session.EngineSymbolTable.FindName(property.EngineName);
					if (engineNameIndex != 0)
					{
						_engineNameTable.Add(property.ToTypeRef(), engineNameIndex);
					}
				}
			}
			else if (child is UhtFunction function)
			{
				_functions ??= [];
				_functions.Add(function);
			}
		}

		/// <summary>
		/// Test to see if the given struct is derived from the base structure
		/// </summary>
		/// <param name="baseStruct">Base structure.</param>
		/// <returns>True if the given structure is the specified base or derives from the base.  If the base is null, the false is returned.</returns>
		public bool IsChildOf(UhtStruct? baseStruct)
		{
			if (baseStruct == null)
			{
				return false;
			}
			for (UhtStruct? current = this; current != null; current = current.Super)
			{
				if (current == baseStruct)
				{
					return true;
				}
			}
			return false;
		}

		private static readonly List<UhtStruct> s_emptyBases = [];
		private List<UhtStruct>? _bases = null;

		#region Resolution support

		/// <inheritdoc/>
		public override void PopulateLocalSymbolTable(IUhtNameTable nameTable)
		{
			foreach (UhtType type in Children)
			{
				if (nameTable.TypeTableType == UhtTypeTableType.Source)
				{
					int sourceSymbolIndex = nameTable.AddName(type.SourceName);
					UhtFindOptions sourceUniqueOptions = type.EngineType.SourceNameLocallyUniqueFindOptions;
					if (sourceUniqueOptions != UhtFindOptions.None)
					{
						UhtValueFastList<UhtType> found = _sourceNameTable.FindTypes(sourceUniqueOptions, sourceSymbolIndex);
						foreach (UhtType existingType in found)
						{
							UhtSymbolTableErrors.DuplicateSourceNameError(type, existingType);
						}
					}
					_sourceNameTable.Add(type.ToTypeRef(), sourceSymbolIndex);
				}
				else if (nameTable.TypeTableType == UhtTypeTableType.Engine && type.EngineType.HasEngineName)
				{
					int engineSymbolIndex = nameTable.AddName(type.EngineName);
					UhtFindOptions engineUniqueOptions = type.EngineType.EngineNameLocallyUniqueFindOptions;
					if (engineUniqueOptions != UhtFindOptions.None)
					{
						UhtValueFastList<UhtType> found = _engineNameTable.FindTypes(engineUniqueOptions, engineSymbolIndex);
						foreach (UhtType existingType in found)
						{
							UhtSymbolTableErrors.DuplicateEngineNameError(type, existingType);
						}
					}
					_engineNameTable.Add(type.ToTypeRef(), engineSymbolIndex);
				}
			}
			base.PopulateLocalSymbolTable(nameTable);
		}

		/// <inheritdoc/>
		public override void ReplaceTypeInSymbolTable(UhtType oldType, UhtType newType)
		{
			bool replaced = _sourceNameTable.Replace(oldType, newType.ToTypeRef(), newType.Session.SourceSymbolTable.FindName(oldType.SourceName), false);
			if (oldType.EngineType.HasEngineName)
			{
				replaced |= _engineNameTable.Replace(oldType, newType.ToTypeRef(), newType.Session.EngineSymbolTable.FindName(oldType.EngineName), false);
			}
			if (!replaced)
			{
				base.ReplaceTypeInSymbolTable(oldType, newType);
			}
		}

		/// <inheritdoc/>
		public override UhtValueFastList<UhtType> FindLocalType(UhtTypeTableType typeTableType, UhtFindOptions options, int symbolIndex)
		{
			return typeTableType switch
			{
				UhtTypeTableType.Engine => _engineNameTable.FindTypes(options, symbolIndex),
				UhtTypeTableType.Source => _sourceNameTable.FindTypes(options, symbolIndex),
				_ => new(),
			};
		}

		/// <inheritdoc/>
		protected override void ResolveSuper(UhtResolvePhase resolvePhase)
		{
			Super?.Resolve(resolvePhase);

			foreach (UhtStruct baseStruct in Bases)
			{
				baseStruct.Resolve(resolvePhase);
			}

			base.ResolveSuper(resolvePhase);
		}

		/// <summary>
		/// Check properties to see if any instances are referenced.
		/// This method does NOT cache the result.
		/// </summary>
		/// <param name="deepScan">If true, the ScanForInstancedReferenced method on the properties will also be called.</param>
		/// <returns></returns>
		public bool ScanForInstancedReferenced(bool deepScan)
		{
			List<UhtType> scanForInstanceReferencedStack = s_scanForInstanceReferencedStack.Value!;
			if (scanForInstanceReferencedStack.Contains(this))
			{
				return false;
			}

			scanForInstanceReferencedStack.Add(this);
			try
			{
				return ScanForInstancedReferencedInternal(deepScan);
			}
			finally
			{
				scanForInstanceReferencedStack.RemoveAt(scanForInstanceReferencedStack.Count - 1);
			}
		}

		/// <summary>
		/// Check properties to see if any instances are referenced.
		/// This method does NOT cache the result.
		/// </summary>
		/// <param name="deepScan">If true, the ScanForInstancedReferenced method on the properties will also be called.</param>
		/// <returns></returns>
		protected virtual bool ScanForInstancedReferencedInternal(bool deepScan)
		{
			foreach (UhtProperty property in Properties)
			{
				if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.ContainsInstancedReference | EPropertyFlags.InstancedReference))
				{
					return true;
				}
				if (deepScan && property.ScanForInstancedReferenced(deepScan))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Resolve any children that couldn't be resolved during the parsing phase.
		/// </summary>
		/// <param name="options">Parsing options</param>
		protected void ResolveProperties(UhtPropertyParseOptions options)
		{
			base.ResolveProperties(_properties, options);
			ResolveVerseProperties();
		}

		/// <summary>
		/// Depending on the mode of the module, validate that the required verse properties exist.
		/// For non-native properties, add them when when we are applying verse instead of just validating
		/// </summary>
		private void ResolveVerseProperties()
		{

			// If this isn't a verse field or we aren't applying verse types, then skip
			if (!IsVerseField || !Module.EnableVerseParser)
			{
				return;
			}

			// Tuple structures are created from Verse tuples and don't have a Verse type
			if (this is UhtScriptStruct structObj && structObj.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VerseTuple))
			{
				return;
			}

			// If we don't have an associated verse type, then generate an error
			if (VerseType == null)
			{
				bool generateError = EngineType switch
				{
					UhtEngineType.Class => true,
					UhtEngineType.Interface => true,
					UhtEngineType.ScriptStruct => true,
					_ => false,
				};
				if (generateError)
				{
					this.LogError($"The {EngineType.LowercaseText} is a Verse type but no matching type found in the Verse source files");
				}
				return;
			}

			// Since binding the verse class to the struct will change the engine name, we now update the 
			// property's engine name to account for the change in the container name
			foreach (UhtProperty property in Properties)
			{
				property.OnOwnersVerseEngineNameChanged();
			}

			// Collect the properties we define an do general validation
			UhtResolvableTypes<UhtProperty, UhtVerseData> resolvables = new();
			foreach (UhtProperty property in Properties)
			{
				resolvables.AddCppType(property.SourceName, property);
			}

			// Validate the members
			foreach (UhtVerseType verseChild in VerseType.Members)
			{

				// Skip things that aren't data
				if (verseChild is not UhtVerseData verseData)
				{
					continue;
				}

				// Data that isn't exported to C++, including data with accessors, doesn't have a C++ declaration
				if (!verseData.IsExported)
				{
					continue;
				}

				// Data without a type (Name := Value) is either a type alias, which VNI doesn't export, or a constant with an
				// inferred type, which can't be determined without analyzing the value
				if (verseData.Type == null && verseData.Value != null)
				{
					continue;
				}

				// If the data doesn't have a property, then signal the error.
				// This should have already been handled, but just in case, generate an error.
				if (verseData.Property == null)
				{
					if (verseData.Type == null)
					{
						verseData.LogError($"Verse data definition \"{verseData.Name}\" does not have a type");
					}
					else
					{
						verseData.LogError($"Verse data definition \"{verseData.Name}\" failed to create a property");
					}
					continue;
				}

				// We don't generate an error if the property can't be found.  The error will be generated by the caller
				// in UhtStruct
				UhtProperty? property = verseData.FindBoundVerseProperty(resolvables);
				resolvables.AddResolution(property, verseData);

				// If the property failed to resolve
				if (property == null)
				{
					// Native types aways generate errors if missing.  We also generate errors if we aren't applying verse types
					if (verseData.IsNative)
					{
						this.LogError($"The Verse {verseData.TypeKind.Name} '{verseData.Outer!.Name}' defines the member '{verseData.Name}' that isn't present.  Add the following code: {verseData.GetCppDeclaration()}");
					}

					// This handles the application of non-native verse types.
					else
					{
						UhtProperty? clonedProperty = verseData.Property!.CreateProperty(this, verseData.CppSourceName);
						if (clonedProperty == null)
						{
							// The runtime requires a property for each data member, so the data can't be dropped
							this.LogError($"The Verse {verseData.TypeKind.Name} '{verseData.Outer!.Name}' defines the member '{verseData.Name}' whose type ({verseData.Property}) can't be represented by a UE property, i.e. it references a type that isn't native");
							continue;
						}

						clonedProperty.TypeExportFlags |= UhtTypeExportFlags.AutoGenerated;
						if (!verseData.Property.IsNativeRepresentation)
						{
							clonedProperty.PropertyExportFlags |= UhtPropertyExportFlags.IsWrappedInRestValue;
						}
						if (verseData.Outer is UhtVerseClass verseClass && verseClass.ClassKind == UhtVerseClassKind.Interface)
						{
							clonedProperty.PropertyFlags |= EPropertyFlags.Virtual;
						}

						AddChild(clonedProperty);
					}
				}

				// If the property resolved
				else
				{

					// Make sure the type is expected
					if (!verseData.Property.IsExpectedProperty(property))
					{
						this.LogError($"The Verse {verseChild.TypeKind.Name} '{verseChild.Name}' defines the member '{verseData.Name}' but appears to be incorrect.  Expected the following code: {verseData.GetCppDeclaration()}");
						continue;
					}

					// When applying Verse types, the tuples of the property are bound to structures created from the Verse tuples
					verseData.Property.BindToUEProperty(property);

					// If we are applying verse types and the type isn't native, then it should be removed from the C++ code. 
					if (!verseData.IsNative && !IsAutoGenerated && !property.IsAutoGenerated)
					{
						property.LogDeprecation($"Please remove '{property.SourceName}' since it isn't native");
					}
				}
			}
		}
		#endregion

		#region Super and base binding helper methods
		/// <summary>
		/// Resolve super identifier
		/// </summary>
		/// <param name="superIdentifier">Token that represent the super</param>
		/// <param name="findOptions">Find options to restrict types</param>
		/// <exception cref="UhtException">Thrown if super can not be found</exception>
		public void BindSuper(UhtTokenList superIdentifier, UhtFindOptions findOptions)
		{
			if (superIdentifier.Tokens.Count > 0)
			{
				Super = (UhtStruct?)FindSourceType(findOptions | UhtFindOptions.NoSelf, superIdentifier);
				if (Super == null)
				{
					throw new UhtException(this, $"Unable to find parent {EngineType.ShortLowercaseText} type for '{SourceName}' named '{superIdentifier}'");
				}
				HeaderFile.AddReferencedHeader(Super);
				MetaData.Parent = Super.MetaData;
			}
		}

		/// <summary>
		/// Resolve bases.  Unlike super, this routine will not generate an error if the type can not be found.
		/// Having unrecognized types is expected.
		/// </summary>
		/// <param name="baseIdentifiers">Collection of bases</param>
		/// <param name="findOptions">Options to restrict types being searched</param>
		public void BindBases(List<UhtTokenList>? baseIdentifiers, UhtFindOptions findOptions)
		{
			if (baseIdentifiers != null)
			{
				foreach (UhtTokenList baseIdentifier in baseIdentifiers)
				{
					// We really only case about interfaces, but we can also handle structs
					UhtStruct? baseStruct = (UhtStruct?)FindSourceType(findOptions | UhtFindOptions.Class | UhtFindOptions.ScriptStruct | UhtFindOptions.NoSelf, baseIdentifier);
					if (baseStruct != null)
					{
						_bases ??= [];
						_bases.Add(baseStruct);
						HeaderFile.AddReferencedHeader(baseStruct);
					}
				}
			}
		}
		#endregion

		#region Validation support
		/// <inheritdoc/>
		protected override UhtValidationOptions Validate(UhtValidationOptions options)
		{
			options = base.Validate(options);
			ValidateSparseClassData();
			return options;
		}

		private static bool CheckUIMinMaxRangeFromMetaData(UhtType child)
		{
			bool inputFlag = child.MetaData.ContainsKey(UhtNames.Input);
			bool visibleFlag = child.MetaData.ContainsKey(UhtNames.Visible);
			if (!inputFlag && !visibleFlag)
			{
				return true;
			}

			string uiMin = child.MetaData.GetValueOrDefault(UhtNames.UIMin);
			string uiMax = child.MetaData.GetValueOrDefault(UhtNames.UIMax);
			if (uiMin.Length == 0 || uiMax.Length == 0)
			{
				return true;
			}

			// NOTE: Old UHT didn't handle parse errors
			if (!Double.TryParse(uiMin, out double minValue))
			{
				minValue = 0;
			}

			if (!Double.TryParse(uiMax, out double maxValue))
			{
				maxValue = 0;
			}

			// NOTE: that we actually allow UIMin == UIMax to disable the range manually.
			return minValue <= maxValue;
		}

		/// <inheritdoc/>
		protected override void ValidateDocumentationPolicy(UhtDocumentationPolicy policy)
		{
			if (policy.ClassOrStructCommentRequired)
			{
				string classTooltip = MetaData.GetValueOrDefault(UhtNames.ToolTip);
				if (classTooltip.Length == 0 || classTooltip.Equals(EngineName, StringComparison.OrdinalIgnoreCase))
				{
					this.LogError($"{EngineType.CapitalizedText} '{SourceName}' does not provide a tooltip / comment (DocumentationPolicy).");
				}
			}

			if (policy.MemberToolTipsRequired)
			{
				Dictionary<string, UhtProperty> toolTipToType = [];
				foreach (UhtProperty property in Properties)
				{
					// we don't require tooltips / comments on hidden properties.
					// only properties exposed to the user interface require documentation.
					bool inputFlag = property.MetaData.ContainsKey(UhtNames.Input);
					bool outputFlag = property.MetaData.ContainsKey(UhtNames.Output);
					bool visibleFlag = property.MetaData.ContainsKey(UhtNames.Visible);
					if (!inputFlag && !outputFlag && !visibleFlag)
					{
						continue;
					}

					string toolTip = property.GetToolTipText();
					if (toolTip.Length == 0 || toolTip == property.GetDisplayNameText())
					{
						property.LogError($"Property '{SourceName}::{property.SourceName}' does not provide a tooltip / comment (DocumentationPolicy).");
						continue;
					}

					if (toolTipToType.TryGetValue(toolTip, out UhtProperty? existing))
					{
						property.LogError($"Property '{SourceName}::{existing.SourceName}' and '{SourceName}::{property.SourceName}' are using identical tooltips (DocumentationPolicy).");
					}
					else
					{
						toolTipToType.Add(toolTip, property);
					}
				}
			}

			if (policy.FloatRangesRequired)
			{
				foreach (UhtType child in Children)
				{
					if (child is UhtDoubleProperty || child is UhtFloatProperty)
					{
						if (!CheckUIMinMaxRangeFromMetaData(child))
						{
							child.LogError($"Property '{SourceName}::{child.SourceName}' does not provide a valid UIMin / UIMax (DocumentationPolicy).");
						}
					}
				}
			}

			// also compare all tooltips to see if they are unique
			if (policy.FunctionToolTipsRequired)
			{
				if (this is UhtClass)
				{
					Dictionary<string, UhtType> toolTipToType = [];
					foreach (UhtFunction function in Functions)
					{
						string toolTip = function.GetToolTipText();
						if (toolTip.Length == 0)
						{
							// NOTE: This does not fire because it doesn't check to see if it matches the display name as above.
							function.LogError($"Function '{SourceName}::{function.SourceName}' does not provide a tooltip / comment (DocumentationPolicy).");
							continue;
						}

						if (toolTipToType.TryGetValue(toolTip, out UhtType? existing))
						{
							function.LogError($"Functions '{SourceName}::{existing.SourceName}' and '{SourceName}::{function.SourceName}' are using identical tooltips / comments (DocumentationPolicy).");
						}
						else
						{
							toolTipToType.Add(toolTip, function);
						}
					}
				}
			}
		}

		private void ValidateSparseClassData()
		{
			// Fetch the data types
			string[]? sparseClassDataTypes = MetaData.GetStringArray(UhtNames.SparseClassDataTypes);
			if (sparseClassDataTypes == null)
			{
				return;
			}

			// Make sure we don't try to have sparse class data inside of a struct instead of a class
			UhtClass? classObj = this as UhtClass;
			if (classObj == null)
			{
				this.LogError($"{EngineType.CapitalizedText} '{SourceName}' contains sparse class data but is not a class.");
				return;
			}

			// for now we only support one sparse class data structure per class
			if (sparseClassDataTypes.Length > 1)
			{
				this.LogError($"Class '{SourceName}' contains multiple sparse class data types");
				return;
			}
			if (sparseClassDataTypes.Length == 0)
			{
				this.LogError($"Class '{SourceName}' has sparse class metadata but does not specify a type");
				return;
			}

			foreach (string sparseClassDataTypeName in sparseClassDataTypes)
			{
				SparseClassDataStruct = Session.EngineSymbolTable.FindType(null, UhtFindOptions.ScriptStruct, sparseClassDataTypeName) as UhtScriptStruct;

				// make sure the sparse class data struct actually exists
				if (SparseClassDataStruct == null)
				{
					this.LogError($"Unable to find sparse data type '{sparseClassDataTypeName}' for class '{SourceName}'");
					continue;
				}

				// check the data struct for invalid properties
				foreach (UhtProperty property in SparseClassDataStruct.Properties)
				{
					if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintAssignable))
					{
						property.LogError($"Sparse class data types can not contain blueprint assignable delegates. Type '{SparseClassDataStruct.EngineName}' Delegate '{property.SourceName}'");
					}

					// all sparse properties should have EditDefaultsOnly
					if (!property.PropertyFlags.HasFlag(EPropertyFlags.Deprecated) && !property.PropertyFlags.HasAllFlags(EPropertyFlags.Edit | EPropertyFlags.DisableEditOnInstance))
					{
						property.LogError($"Sparse class data types must be VisibleDefaultsOnly or EditDefaultsOnly. Type '{SparseClassDataStruct.EngineName}' Property '{property.SourceName}'");
					}

					// no sparse properties should have BlueprintReadWrite
					if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintVisible) && !property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintReadOnly))
					{
						property.LogError($"Sparse class data types must not be BlueprintReadWrite. Type '{SparseClassDataStruct.EngineName}' Property '{property.SourceName}'");
					}
				}

				// if the class's parent has a sparse class data struct then the current class must also use the same struct or one that inherits from it
				UhtClass? superClass = classObj.SuperClass;
				if (superClass != null)
				{
					string[]? superSparseClassDataTypes = superClass.MetaData.GetStringArray(UhtNames.SparseClassDataTypes);
					if (superSparseClassDataTypes != null)
					{
						foreach (string superSparseClassDataTypeName in superSparseClassDataTypes)
						{
							UhtScriptStruct? superSparseScriptStruct = Session.EngineSymbolTable.FindType(null, UhtFindOptions.ScriptStruct, superSparseClassDataTypeName) as UhtScriptStruct;
							if (superSparseScriptStruct != null)
							{
								if (!SparseClassDataStruct.IsChildOf(superSparseScriptStruct))
								{
									this.LogError(
										$"Class '{SourceName}' is a child of '{superClass.SourceName}' but its sparse class data struct " +
										$"'{SparseClassDataStruct.EngineName}', does not inherit from '{superSparseScriptStruct.EngineName}'.");
								}
							}
						}
					}
				}
			}
		}
		#endregion

		/// <inheritdoc/>
		public override void CollectReferences(IUhtReferenceCollector collector)
		{
			base.CollectReferences(collector);
			collector.AddObjectReference(SparseClassDataStruct, UhtSingletonType.ConstInit);
		}

		/// <inheritdoc/>
		public override void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			base.CollectHeaders(headers, mode | UhtPropertyHeaderMode.StructPropertyRererences);
		}
	}
}
