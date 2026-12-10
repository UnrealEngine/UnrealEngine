// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Interface for a class that can serialize an action type
	/// </summary>
	interface IActionSerializer
	{
		/// <summary>
		/// The action type
		/// </summary>
		Type Type { get; }

		/// <summary>
		/// Read the action from an archive
		/// </summary>
		/// <param name="reader">Reader for the action</param>
		/// <returns>New action</returns>
		IExternalAction Read(BinaryArchiveReader reader);

		/// <summary>
		/// Writes an action to an archive
		/// </summary>
		/// <param name="writer">Writer for the archive</param>
		/// <param name="action">The action to write</param>
		void Write(BinaryArchiveWriter writer, IExternalAction action);
	}

	/// <summary>
	/// Generic base class for an action serializer
	/// </summary>
	/// <typeparam name="TAction"></typeparam>
	abstract class ActionSerializerBase<TAction> : IActionSerializer where TAction : IExternalAction
	{
		/// <inheritdoc/>
		public Type Type => typeof(TAction);

		/// <inheritdoc/>
		IExternalAction IActionSerializer.Read(BinaryArchiveReader reader) => Read(reader);

		/// <inheritdoc/>
		void IActionSerializer.Write(BinaryArchiveWriter writer, IExternalAction action) => Write(writer, (TAction)action);

		/// <summary>
		/// Read the action from an archive
		/// </summary>
		/// <param name="reader">Reader for the action</param>
		/// <returns>New action</returns>
		public abstract TAction Read(BinaryArchiveReader reader);

		/// <summary>
		/// Writes an action to an archive
		/// </summary>
		/// <param name="writer">Writer for the archive</param>
		/// <param name="action">The action to write</param>
		public abstract void Write(BinaryArchiveWriter writer, TAction action);
	}

	/// <summary>
	/// Helper methods for registering serializers and serializing actions
	/// </summary>
	static class ActionSerialization
	{
		/// <summary>
		/// Map from type name to deserializing constructor
		/// </summary>
		static readonly IReadOnlyDictionary<Type, IActionSerializer> s_typeToSerializer;

		/// <summary>
		/// Map from serializer name to instance
		/// </summary>
		static readonly IReadOnlyDictionary<string, IActionSerializer> s_nameToSerializer;

#pragma warning disable CA1810 // Initialize reference type static fields inline
		/// <summary>
		/// Creates a map of type name to constructor
		/// </summary>
		/// <returns></returns>
		static ActionSerialization()
		{
			Dictionary<Type, IActionSerializer> typeToSerializerDict = [];
			Dictionary<string, IActionSerializer> nameToSerializerDict = new(StringComparer.Ordinal);

			Type[] types = Assembly.GetExecutingAssembly().GetTypes();
			foreach (Type type in types)
			{
				if (type.IsClass && !type.IsAbstract && typeof(IActionSerializer).IsAssignableFrom(type))
				{
					IActionSerializer serializer = (IActionSerializer)Activator.CreateInstance(type)!;
					typeToSerializerDict[serializer.Type] = serializer;
					nameToSerializerDict[type.Name] = serializer;
				}
			}

			s_typeToSerializer = typeToSerializerDict;
			s_nameToSerializer = nameToSerializerDict;
		}
#pragma warning restore CA1810

		/// <summary>
		/// Read an action from the given archive
		/// </summary>
		/// <param name="reader">Reader to deserialize from</param>
		/// <returns>New action</returns>
		public static IExternalAction ReadAction(this BinaryArchiveReader reader)
		{
			IActionSerializer serializer = reader.ReadObjectReference(() => ReadSerializer(reader))!;
			return serializer.Read(reader);
		}

		/// <summary>
		/// Reads a type name and find its registered constructor from an archive
		/// </summary>
		/// <param name="reader">Archive to read from</param>
		/// <returns>New constructor info</returns>
		static IActionSerializer ReadSerializer(BinaryArchiveReader reader)
		{
			string name = reader.ReadString()!;

			IActionSerializer? serializer;
			if (!s_nameToSerializer.TryGetValue(name, out serializer))
			{
				throw new BuildException("Unable to find action type '{0}'", name);
			}

			return serializer;
		}

		/// <summary>
		/// Writes an action to the given archive
		/// </summary>
		/// <param name="writer">Writer to serialize the action to</param>
		/// <param name="action">Action to serialize</param>
		public static void WriteAction(this BinaryArchiveWriter writer, IExternalAction action)
		{
			Type type = action.GetType();

			IActionSerializer? serializer;
			if (!s_typeToSerializer.TryGetValue(type, out serializer))
			{
				throw new BuildException("Unable to find serializer for action type '{0}'", type.Name);
			}

			writer.WriteObjectReference(serializer, () => writer.WriteString(serializer.GetType().Name));
			serializer.Write(writer, action);
		}
	}
}
