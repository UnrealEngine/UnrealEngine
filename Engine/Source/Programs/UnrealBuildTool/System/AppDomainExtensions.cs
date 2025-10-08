// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Reflection;

namespace UnrealBuildBase
{

	/// <summary>
	/// Extensions to AppDomain
	/// </summary>
	public static class AppDomainExtensions
	{
		/// <summary>
		/// Using reflection to find all subclasses for a class.
		/// Will check which assembly that class is in, then traverse that assmbly plus all assemblies depending on that assembly
		/// to find the base classes. This is much more efficient than parsing all loaded assemblies to find subclasses
		/// </summary>
		/// <param name="domain">AppDomain to use</param>
		/// <param name="baseClass">Base class to use</param>
		public static IEnumerable<Type> EnumerateSubclasses(this AppDomain domain, Type baseClass)
		{
			Assembly baseAsm = baseClass.Assembly;
			AssemblyName baseAsmName = baseAsm.GetName();

			// Only search in assemblies that are either baseClass's assembly or assemblies depending on it
			foreach (Assembly asm in domain.GetAssemblies())
			{
				if (asm.IsDynamic)
				{
					continue;
				}

				if (!ReferenceEquals(asm, baseAsm))
				{
					try
					{
						AssemblyName[] refs = asm.GetReferencedAssemblies();

						bool referencesBase = false;
						for (int i = 0; i < refs.Length; i++)
						{
							if (AssemblyName.ReferenceMatchesDefinition(refs[i], baseAsmName))
							{
								referencesBase = true;
								break;
							}
						}
						if (!referencesBase)
						{
							continue;
						}
					}
					catch
					{
						continue;
					}
				}

				Type[] types = asm.SafeGetLoadedTypes();

				for (int i = 0; i < types.Length; i++)
				{
					Type t = types[i];
					if (t != null && t.IsClass && !t.IsAbstract && t.IsSubclassOf(baseClass))
					{
						yield return t;
					}
				}
			}
		}
	}
}