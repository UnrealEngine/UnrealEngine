// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox;

/// <summary>
/// Provides directory paths scoped to the requesting component <typeparamref name="T"/>, isolating each
/// component's data from others. The storage key is taken from <typeparamref name="T"/>'s
/// <see cref="AppStorageIdAttribute"/> — a single in-code declaration that is resolved automatically wherever
/// <c>IAppDirectories&lt;T&gt;</c> is injected, the way the CLR type name would be, but stable across renames.
/// <typeparamref name="T"/> must carry the attribute. All returned directories are guaranteed to exist on return.
/// </summary>
public interface IAppDirectories<T>
{
	/// <summary>
	/// Returns the component's durable data directory. Contents survive application restarts and
	/// are not auto-cleared.
	/// </summary>
	/// <exception cref="AppDirectoryException">The directory could not be created.</exception>
	DirectoryReference GetDataDirectory();

	/// <summary>
	/// Returns the component's regenerable cache directory. Contents may be cleared by the host.
	/// </summary>
	/// <exception cref="AppDirectoryException">The directory could not be created.</exception>
	DirectoryReference GetCacheDirectory();
}

/// <summary>A directory required by the component could not be created.</summary>
public sealed class AppDirectoryException : Exception
{
	/// <summary>Creates an application-directory exception.</summary>
	/// <param name="message">The error message.</param>
	public AppDirectoryException(string message) : base(message) { }

	/// <summary>Creates an application-directory exception with an inner exception.</summary>
	/// <param name="message">The error message.</param>
	/// <param name="inner">The underlying directory failure.</param>
	public AppDirectoryException(string message, Exception inner) : base(message, inner) { }
}

/// <summary>
/// Declares the stable storage id for a component used with <see cref="IAppDirectories{T}"/>. The id — not
/// the CLR type name — keys the component's on-disk directories, so renaming or moving the type does not
/// move its data. Declared once on the type and resolved automatically wherever the type is injected.
/// </summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = false, Inherited = false)]
public sealed class AppStorageIdAttribute : Attribute
{
	/// <summary>
	/// The storage id becomes the component's directory name. It must be a portable path segment that does
	/// not end with a space or dot, use a Windows reserved device name, or equal <c>Cache</c>, the shared root
	/// every component's cache directory sits under. These constraints are enforced when the id is resolved, with an
	/// <see cref="AppDirectoryException"/> on violation.
	/// </summary>
	public string Id { get; }

	/// <summary>Creates an application storage identifier.</summary>
	/// <param name="id">The stable directory name for the component.</param>
	public AppStorageIdAttribute(string id) => Id = id;
}
