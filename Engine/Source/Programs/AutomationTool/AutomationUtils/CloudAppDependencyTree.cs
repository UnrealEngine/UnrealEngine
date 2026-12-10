// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using AutomationUtils.Automation;
using EpicGames.Core;

namespace AutomationUtils;

public class CloudAppDependencyTree
{
	
	/** A single node in the dependency tree representing a content artifact. */
	private class Entry
	{
		/** The product namespace that owns this artifact. */
		public string Namespace = "";
		/** The catalog ID used to entitle this artifact. */
		public string CatalogItemId = "";
		/** The artifact IDs that this entry depends on. */
		public HashSet<string> Dependencies = new();

		public JsonObject ToJson()
		{
			JsonObject Json = new JsonObject();
			Json.AddOrSetFieldValue("namespace", Namespace);
			Json.AddOrSetFieldValue("catalogItemId", CatalogItemId);
			Json.AddOrSetFieldValue("dependencies", Dependencies.ToArray());
			return Json;
		}

		public void FromJson(JsonObject Json)
		{
			Namespace = Json.GetStringField("namespace");
			CatalogItemId = Json.GetStringField("catalogItemId");
			Dependencies = Json.GetStringArrayField("dependencies").ToHashSet();
		}
	}
	
	/** Alias -> Artifact ID */
	private Dictionary<string, string> Aliases;
	/** Artifact ID -> Entry */
	private Dictionary<string, Entry> Entries;
	
	public CloudAppDependencyTree()
	{
		Aliases = new Dictionary<string, string>();
		Entries = new Dictionary<string, Entry>();
	}

	public IEnumerable<string> GetAliases()
	{
		return Aliases.Keys;
	}

	/// <summary>
	/// Checks whether the tree has an entry for an artifact. Only artifacts with an entry are valid dependencies.
	/// </summary>
	/// <param name="ArtifactId">The artifact ID to look for</param>
	/// <returns>True if an entry exists for the artifact</returns>
	public bool ContainsArtifact(string ArtifactId)
	{
		return Entries.ContainsKey(ArtifactId);
	}

	/// <summary>
	/// Finds the alias of the base app, which is the only entry in the tree without dependencies since every other entry is installed on top of it.
	/// </summary>
	/// <param name="BaseAppAlias">The alias of the base app</param>
	/// <returns>True if exactly one entry has no dependencies and that entry has exactly one alias</returns>
	public bool TryGetBaseAppAlias(out string BaseAppAlias)
	{
		BaseAppAlias = null;
		List<string> BaseArtifactIds = Entries.Where(Node => Node.Value.Dependencies.Count == 0).Select(Node => Node.Key).ToList();
		if (BaseArtifactIds.Count != 1)
		{
			return false;
		}
		List<string> BaseAliases = Aliases.Where(Alias => Alias.Value == BaseArtifactIds[0]).Select(Alias => Alias.Key).ToList();
		if (BaseAliases.Count != 1)
		{
			return false;
		}
		BaseAppAlias = BaseAliases[0];
		return true;
	}

	public void AddEntry(string CloudAppName, string ArtifactId, string Namespace, string CatalogItemId, List<string> Dependencies)
	{
		if (string.IsNullOrEmpty(CloudAppName))
		{
			throw new ArgumentException("Cannot add an entry with an empty or null cloud app name to a dependency tree.");
		}
		if (string.IsNullOrEmpty(ArtifactId))
		{
			throw new ArgumentException("Cannot add an entry with an empty or null artifact ID to a dependency tree.");
		}
		if (string.IsNullOrEmpty(Namespace))
		{
			throw new ArgumentException("Cannot add an entry with an empty or null namespace to a dependency tree.");
		}
		if (string.IsNullOrEmpty(CatalogItemId))
		{
			throw new ArgumentException("Cannot add an entry with an empty or null catalog ID to a dependency tree.");
		}
		Entry NewEntry = new Entry
		{
			Namespace = Namespace,
			CatalogItemId = CatalogItemId,
			Dependencies = Dependencies?.ToHashSet() ?? new HashSet<string>()
		};
		// Prevent entries from depending on themselves
		NewEntry.Dependencies.Remove(ArtifactId);
		Entries.Add(ArtifactId, NewEntry);
		Aliases.Add(CloudAppName, ArtifactId);
	}

	/// <summary>
	/// Updates the ID values associated the provided cloud app.
	/// </summary>
	/// <param name="CloudAppName">The name/alias of the cloud app to update.</param>
	/// <param name="NewArtifactId">The new artifact ID to associate with the cloud app.</param>
	/// <param name="NewNamespace">The new product namespace to associate with the cloud app.</param>
	/// <param name="NewCatalogId">The new catalog item ID to associate with the cloud app.</param>
	/// <exception cref="ArgumentException">If any provided arguments are null or empty, or if the specified cloud app does not exist in this tree.</exception>
	public void UpdateCloudAppIdValues(string CloudAppName, string NewArtifactId, string NewNamespace, string NewCatalogId)
	{
		if (!Aliases.TryGetValue(CloudAppName, out string OldArtifactId))
		{
			throw new ArgumentException($"Cannot update cloud app '{CloudAppName}' because it does not exist in this tree.");
		}
		if (Entries.ContainsKey(NewArtifactId))
		{
			throw new ArgumentException($"Cannot update cloud app '{CloudAppName}' with the new artifact ID '{NewArtifactId}' because the new value is already present in the tree.");
		}
		if (NewCatalogId == null)
		{
			throw new ArgumentException("Null catalog item ID values are not valid for use in cloud app dependency trees.");
		}
		if (string.IsNullOrEmpty(NewNamespace))
		{
			throw new ArgumentException("Empty or null namespace values are not valid for use in cloud app dependency trees.");
		}
		// Swap entry key
		if (Entries.Remove(OldArtifactId, out Entry OldEntry))
		{
			OldEntry.CatalogItemId = NewCatalogId;
			OldEntry.Namespace = NewNamespace;
			Entries.Add(NewArtifactId, OldEntry);
		}
		// Swap alias table entries
		List<string> AliasKeys = Aliases.Keys.ToList();
		foreach (var Alias in AliasKeys)
		{
			if (Aliases.TryGetValue(Alias, out string Id) && Id == OldArtifactId)
			{
				Aliases[Alias] = NewArtifactId;
			}
		}
		// Swap dependencies
		foreach (KeyValuePair<string, Entry> Node in Entries)
		{
			if (Node.Value.Dependencies.Remove(OldArtifactId))
			{
				Node.Value.Dependencies.Add(NewArtifactId);
			}
		}
	}

	/// <summary>
	/// Removes a cloud app from the tree. Entries that depended on it inherit its dependencies, so they still reach the base app.
	/// </summary>
	/// <param name="CloudAppName">The name/alias of the cloud app to remove.</param>
	/// <exception cref="ArgumentException">If the specified cloud app does not exist in this tree, or is the base app.</exception>
	public void RemoveCloudApp(string CloudAppName)
	{
		if (!Aliases.TryGetValue(CloudAppName, out string ArtifactId))
		{
			throw new ArgumentException($"Cannot remove cloud app '{CloudAppName}' because it does not exist in this tree.");
		}
		if (!Entries.TryGetValue(ArtifactId, out Entry RemovedEntry) || RemovedEntry.Dependencies.Count == 0)
		{
			throw new ArgumentException($"Cannot remove cloud app '{CloudAppName}' because it is the base app or has no entry in this tree.");
		}
		if (Aliases.Count(Alias => Alias.Value == ArtifactId) > 1)
		{
			throw new ArgumentException($"Cannot remove cloud app '{CloudAppName}' because its artifact ID '{ArtifactId}' is shared with other aliases.");
		}

		Entries.Remove(ArtifactId);
		Aliases.Remove(CloudAppName);
		foreach (Entry Node in Entries.Values)
		{
			if (Node.Dependencies.Remove(ArtifactId))
			{
				Node.Dependencies.UnionWith(RemovedEntry.Dependencies);
			}
		}
	}

	/// <summary>
	/// Creates a dependency tree containing placeholder values for the artifact ID, catalog ID, and namespace on each entry. For production use please
	/// update the values of the generated tree for each cloud app by using the UpdateCloudAppIdValues function.
	/// </summary>
	/// <param name="Components">The install components to build the dependency tree from. The base install component name is the alias for all base game
	/// content, including optional base install content, and only non-empty modular DLC get their own entry.</param>
	/// <returns>The template dependency tree</returns>
	public static CloudAppDependencyTree CreateTemplateFromInstallComponents(IReadOnlyDictionary<string, WindowsPlatformInstallComponent> Components)
	{
		// Loading components validates that there is exactly one base install component
		string BaseAppName = Components.Values.Single(Component => Component.IsBaseInstall).Name;
		CloudAppDependencyTree TemplateTree = new CloudAppDependencyTree();
		TemplateTree.Aliases.Add(BaseAppName, BaseAppName);
		TemplateTree.Entries.Add(BaseAppName, new Entry());
		foreach (WindowsPlatformInstallComponent Component in Components.Values.Where(Component => Component.IsModularDLC && !Component.IsEmpty).OrderBy(Component => Component.Name, StringComparer.OrdinalIgnoreCase))
		{
			// Component dependencies already include indirect dependencies and never include the component itself. Component validation
			// guarantees every non-empty modular DLC depends on the base install, so the base app stays the only entry without dependencies.
			HashSet<string> CloudAppDependencies = new HashSet<string>();
			foreach (string DependencyName in Component.Dependencies)
			{
				WindowsPlatformInstallComponent Dependency = Components[DependencyName];
				if (!Dependency.IsModularDLC)
				{
					// Base install and optional base install content all lives in the base app
					CloudAppDependencies.Add(BaseAppName);
				}
				else if (!Dependency.IsEmpty)
				{
					CloudAppDependencies.Add(Dependency.Name);
				}
				// An empty modular DLC has no artifact or content to depend on, so it is skipped
			}
			TemplateTree.Aliases.Add(Component.Name, Component.Name);
			TemplateTree.Entries.Add(Component.Name, new Entry() { Dependencies = CloudAppDependencies });
		}

		return TemplateTree;
	}

	public JsonObject ToJson()
	{
		JsonObject Json = new JsonObject();
		JsonObject AliasesObject = new JsonObject();
		JsonObject EntriesObject = new JsonObject();
		foreach (KeyValuePair<string, string> Alias in Aliases)
		{
			AliasesObject.AddOrSetFieldValue(Alias.Key, Alias.Value);
		}
		foreach (KeyValuePair<string, Entry> Node in Entries)
		{
			EntriesObject.AddOrSetFieldValue(Node.Key, Node.Value.ToJson());
		}
		Json.AddOrSetFieldValue("aliases", AliasesObject);
		Json.AddOrSetFieldValue("entries", EntriesObject);
		return Json;
	}

	public bool FromJson(JsonObject Json)
	{
		if (Json.TryGetObjectArrayField("elements", out JsonObject[] Elements))
		{
			// If there is an elements field we are processing a list of trees from the backend, find the latest revision
			int LatestRevision = 0; // Note that revisions start at 1
			JsonObject LatestTree = null;
			foreach (JsonObject Element in Elements)
			{
				if (!Element.TryGetIntegerField("rvn", out int Revision))
				{
					continue;
				}
				if (Revision > LatestRevision)
				{
					LatestRevision = Revision;
					LatestTree = Element;
				}
			}

			if (LatestTree != null)
			{
				// Just target the latest tree, ignore the other entries
				Json = LatestTree;
			}
			else
			{
				// We failed to find any trees or the revision values were busted, fail to parse
				return false;
			}
		}
		if (!Json.TryGetObjectField("aliases", out JsonObject AliasesObject))
		{
			return false;
		}
		if (!Json.TryGetObjectField("entries", out JsonObject EntriesObject))
		{
			return false;
		}
		foreach (string AliasKey in AliasesObject.KeyNames)
		{
			Aliases.Add(AliasKey, AliasesObject.GetStringField(AliasKey));
		}
		foreach (string Artifact in EntriesObject.KeyNames)
		{
			Entry NewEntry = new Entry();
			NewEntry.FromJson(EntriesObject.GetObjectField(Artifact));
			Entries.Add(Artifact, NewEntry);
		}
		return true;
	}

	public override string ToString()
	{
		return ToJson().ToJsonString();
	}

	public static bool TryParse(string JsonText, out CloudAppDependencyTree Tree)
	{
		Tree = null;
		if (!JsonObject.TryParse(JsonText, out JsonObject Json))
		{
			return false;
		}
		CloudAppDependencyTree Result = new CloudAppDependencyTree();
		if (!Result.FromJson(Json))
		{
			return false;
		}
		Tree = Result;
		return true;
	}
}