// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.Shell;
using System;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Security.Cryptography;

namespace UnrealVS
{
	/// <summary>Stable modern moniker, independent of the legacy property/storage name.</summary>
	[AttributeUsage(AttributeTargets.Property)]
	internal sealed class UnrealVSSettingAttribute : Attribute
	{
		public string Moniker { get; }
		public UnrealVSSettingAttribute(string moniker) => Moniker = moniker;
	}

	/// <summary>
	/// Let modern DialogPage hosts bind/observe Unified Settings, without referencing
	/// a VS-2026-only attribute in the assembly metadata loaded by older VS versions.
	/// </summary>
	internal sealed class UnrealVSSettingsProvider : TypeDescriptionProvider
	{
		readonly PropertyDescriptorCollection _properties;

		UnrealVSSettingsProvider(TypeDescriptionProvider parent, Type optionsType, Type monikerAttribute)
			: base(parent)
		{
			_properties = new PropertyDescriptorCollection(parent.GetTypeDescriptor(optionsType).GetProperties()
				.Cast<PropertyDescriptor>().Select(property =>
				{
					UnrealVSSettingAttribute setting = (UnrealVSSettingAttribute)property.Attributes[typeof(UnrealVSSettingAttribute)];
					if (setting == null) { return property; }
					Attribute attribute = (Attribute)Activator.CreateInstance(monikerAttribute, setting.Moniker);
					// Native IsLegacyValue defaults to true: keep using the legacy value/migration mapping.
					return TypeDescriptor.CreateProperty(optionsType, property, attribute);
				}).ToArray(), true);
		}

		public static void Register(Type optionsType)
		{
			Type attribute = typeof(DialogPage).Assembly.GetType("Microsoft.VisualStudio.Shell.UnifiedSettingsMonikerAttribute", false);
			if (attribute != null)
			{
				TypeDescriptor.AddProvider(new UnrealVSSettingsProvider(TypeDescriptor.GetProvider(optionsType), optionsType, attribute), optionsType);
			}
		}

		public override ICustomTypeDescriptor GetTypeDescriptor(Type objectType, object instance)
			=> new Descriptor(base.GetTypeDescriptor(objectType, instance), _properties);

		sealed class Descriptor : CustomTypeDescriptor
		{
			readonly PropertyDescriptorCollection _properties;
			public Descriptor(ICustomTypeDescriptor parent, PropertyDescriptorCollection properties) : base(parent) => _properties = properties;
			public override PropertyDescriptorCollection GetProperties() => _properties;
			public override PropertyDescriptorCollection GetProperties(Attribute[] attributes)
				=> attributes == null || attributes.Length == 0 ? _properties
					: new PropertyDescriptorCollection(_properties.Cast<PropertyDescriptor>()
						.Where(property => attributes.All(attribute => property.Attributes.Contains(attribute))).ToArray(), true);
		}
	}

	/// <summary>Registration-only equivalent of newer ProvideSettingsManifest; safe on the original VS 2022 SDK.</summary>
	[AttributeUsage(AttributeTargets.Class)]
	internal sealed class ProvideUnrealVSSettingsAttribute : RegistrationAttribute
	{
		public override void Register(RegistrationContext context)
		{
			using (Key key = context.CreateKey("SettingsManifests\\" + context.ComponentType.GUID.ToString("B")))
			{
				key.SetValue("", context.ComponentType.FullName);
				// ComponentPath is the package folder (or install-time token). CodeBase includes
				// the assembly filename; taking ComponentPath's parent would point outside the package.
				key.SetValue("ManifestPath", Path.Combine(context.ComponentPath, "UnrealVS.settings.json"));
				// Content-based rather than wall-clock-based, so no-op builds leave registration stable.
				using (Stream manifest = context.ComponentType.Assembly.GetManifestResourceStream("UnrealVS.SettingsRegistration"))
				{
					if (manifest == null)
					{
						// The cache tag is an optimization, not a reason to abort package registration.
						// Remain stable for this binary and invalidate the cache when it is rebuilt.
						context.Log?.WriteLine("UnrealVS: warning: missing embedded resource 'UnrealVS.SettingsRegistration'; using an assembly-based cache tag. Check the project's EmbeddedResource LogicalName.");
						key.SetValue("CacheTag", BitConverter.ToInt64(context.ComponentType.Assembly.ManifestModule.ModuleVersionId.ToByteArray(), 0) & Int64.MaxValue);
					}
					else
					{
						using (SHA256 hash = SHA256.Create())
						{
							key.SetValue("CacheTag", BitConverter.ToInt64(hash.ComputeHash(manifest), 0) & Int64.MaxValue);
						}
					}
				}
			}
		}

		public override void Unregister(RegistrationContext context)
			=> context.RemoveKey("SettingsManifests\\" + context.ComponentType.GUID.ToString("B"));
	}
}
