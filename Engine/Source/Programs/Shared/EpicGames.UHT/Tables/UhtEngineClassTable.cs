// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Tables
{
	/// <summary>
	/// Represents an engine class in the engine class table
	/// </summary>
	public struct UhtEngineClass
	{
		/// <summary>
		/// The name of the engine class excluding any prefix
		/// </summary>
		public string Name { get; set; }

		/// <summary>
		/// If true, this class is a property
		/// </summary>
		public bool IsProperty { get; set; }
	}

	/// <summary>
	/// Table of all known engine class names.
	/// </summary>
	public class UhtEngineClassTable
	{
		/// <summary>
		/// Internal mapping from engine class name to information
		/// </summary>
		private readonly Dictionary<StringView, UhtEngineClass> _engineClasses = [];

		/// <summary>
		/// Test to see if the given class name is a property
		/// </summary>
		/// <param name="name">Name of the class without the prefix</param>
		/// <returns>True if the class name is a property.  False if the class name isn't a property or isn't an engine class.</returns>
		public bool IsValidPropertyTypeName(StringView name)
		{
			if (_engineClasses.TryGetValue(name, out UhtEngineClass engineClass))
			{
				return engineClass.IsProperty;
			}
			return false;
		}

		/// <summary>
		/// Add an entry to the table
		/// </summary>
		/// <param name="type">Owning type of the attribute</param>
		/// <param name="engineClassAttribute">The located attribute</param>
		public void OnEngineClassAttribute(Type type, UhtEngineClassAttribute engineClassAttribute)
		{
			bool isProperty = type == typeof(UhtProperty) || type.IsSubclassOf(typeof(UhtProperty));
			AddEngineClass(engineClassAttribute.Name, isProperty);
			foreach (string name in engineClassAttribute.Names)
			{
				AddEngineClass(name, isProperty);
			}
		}

		private void AddEngineClass(string? name, bool isProperty)
		{
			if (!String.IsNullOrEmpty(name))
			{
				_engineClasses.Add(name, new UhtEngineClass { Name = name, IsProperty = isProperty });
			}
		}
	}
}
