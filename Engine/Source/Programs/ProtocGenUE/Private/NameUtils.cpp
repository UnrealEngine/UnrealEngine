// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NameUtils.h"

#include <cctype>
#include <vector>

namespace ProtocGenUE
{
	namespace
	{
		// Split an identifier on '_' and on lower->upper boundaries into word tokens.
		std::vector<std::string> SplitWords(std::string_view In)
		{
			std::vector<std::string> Words;
			std::string Current;
			for (size_t i = 0; i < In.size(); ++i)
			{
				const char c = In[i];
				if (c == '_')
				{
					if (!Current.empty()) { Words.push_back(Current); Current.clear(); }
					continue;
				}
				// Treat a lower/digit -> upper transition as a word break so that
				// existing camelCase identifiers are re-segmented cleanly.
				if (!Current.empty()
					&& std::isupper(static_cast<unsigned char>(c))
					&& !std::isupper(static_cast<unsigned char>(Current.back())))
				{
					Words.push_back(Current);
					Current.clear();
				}
				Current.push_back(c);
			}
			if (!Current.empty()) { Words.push_back(Current); }
			return Words;
		}

		std::string Capitalize(std::string Word)
		{
			if (Word.empty()) { return Word; }
			Word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(Word[0])));
			for (size_t i = 1; i < Word.size(); ++i)
			{
				Word[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(Word[i])));
			}
			return Word;
		}

		std::string JoinUpperCamel(const std::vector<std::string>& Words)
		{
			std::string Result;
			for (const std::string& W : Words)
			{
				Result += Capitalize(W);
			}
			return Result;
		}
	}

	std::string ToUpperCamel(std::string_view Identifier)
	{
		return JoinUpperCamel(SplitWords(Identifier));
	}

	std::string ScreamingSnakeToUpperCamel(std::string_view Identifier)
	{
		// SCREAMING_SNAKE has no internal case info; split only on '_'.
		std::vector<std::string> Words;
		std::string Current;
		for (char c : Identifier)
		{
			if (c == '_')
			{
				if (!Current.empty()) { Words.push_back(Current); Current.clear(); }
			}
			else
			{
				Current.push_back(c);
			}
		}
		if (!Current.empty()) { Words.push_back(Current); }
		return JoinUpperCamel(Words);
	}

	std::string PackageToNamespace(std::string_view Package)
	{
		std::string Result;
		for (char c : Package)
		{
			if (c == '.') { Result += "::"; }
			else { Result.push_back(c); }
		}
		return Result;
	}

	std::string MessageStructName(const google::protobuf::Descriptor* Message)
	{
		// Walk up containing_type() to build the mangled "Outer_Inner" suffix, then prefix 'F'.
		std::string Suffix = std::string(Message->name());
		const google::protobuf::Descriptor* Parent = Message->containing_type();
		while (Parent != nullptr)
		{
			Suffix = std::string(Parent->name()) + "_" + Suffix;
			Parent = Parent->containing_type();
		}
		return "F" + Suffix;
	}

	std::string EnumName(const google::protobuf::EnumDescriptor* Enum)
	{
		std::string Suffix = std::string(Enum->name());
		const google::protobuf::Descriptor* Parent = Enum->containing_type();
		while (Parent != nullptr)
		{
			Suffix = std::string(Parent->name()) + "_" + Suffix;
			Parent = Parent->containing_type();
		}
		return "E" + Suffix;
	}

	std::string QualifiedMessageName(const google::protobuf::Descriptor* Message)
	{
		const std::string Ns = PackageToNamespace(Message->file()->package());
		const std::string Name = MessageStructName(Message);
		return Ns.empty() ? Name : ("::" + Ns + "::" + Name);
	}

	std::string QualifiedEnumName(const google::protobuf::EnumDescriptor* Enum)
	{
		const std::string Ns = PackageToNamespace(Enum->file()->package());
		const std::string Name = EnumName(Enum);
		return Ns.empty() ? Name : ("::" + Ns + "::" + Name);
	}

	std::string ServiceStubName(const google::protobuf::ServiceDescriptor* Service)
	{
		return "F" + ToUpperCamel(Service->name()) + "Stub";
	}

	std::string GrpcServiceName(const google::protobuf::ServiceDescriptor* Service)
	{
		// RAW proto names, dot-joined with the file package.
		const std::string Package = std::string(Service->file()->package());
		const std::string Raw = std::string(Service->name());
		return Package.empty() ? Raw : (Package + "." + Raw);
	}

	std::string GrpcMethodPath(const google::protobuf::MethodDescriptor* Method)
	{
		return "/" + GrpcServiceName(Method->service()) + "/" + std::string(Method->name());
	}

	std::string MessageTypeInNamespace(const google::protobuf::Descriptor* Message,
		const std::string& NamespaceContext)
	{
		const std::string Ns = PackageToNamespace(Message->file()->package());
		const std::string Name = MessageStructName(Message);
		// Emit unqualified when the message lives in the same namespace as the
		// file we are generating into; otherwise globally qualify (leading '::') so a package
		// prefix cannot be captured by a nested namespace of the current package.
		if (Ns == NamespaceContext)
		{
			return Name;
		}
		return Ns.empty() ? Name : ("::" + Ns + "::" + Name);
	}

	std::string FieldMemberName(const google::protobuf::FieldDescriptor* Field)
	{
		return ToUpperCamel(Field->name());
	}

	std::string FieldNumberConstName(const google::protobuf::FieldDescriptor* Field)
	{
		return "FieldNumber_" + ToUpperCamel(Field->name());
	}

	std::string EnumValueName(const google::protobuf::EnumValueDescriptor* Value)
	{
		return ScreamingSnakeToUpperCamel(Value->name());
	}

	std::string OutputFileName(const google::protobuf::FileDescriptor* File, const char* Suffix)
	{
		std::string Path = std::string(File->name()); // e.g. "demo/sample.proto"
		const size_t Dot = Path.rfind(".proto");
		if (Dot != std::string::npos && Dot == Path.size() - 6)
		{
			Path = Path.substr(0, Dot);
		}
		// Normalize backslashes just in case.
		for (char& c : Path) { if (c == '\\') { c = '/'; } }
		return Path + Suffix;
	}

	std::string HeaderIncludePath(const google::protobuf::FileDescriptor* File)
	{
		return OutputFileName(File, ".pb.h");
	}

	std::string SanitizeForToken(const std::string& In)
	{
		std::string Out;
		for (char c : In)
		{
			if (std::isalnum(static_cast<unsigned char>(c))) { Out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c)))); }
			else { Out.push_back('_'); }
		}
		return Out;
	}
}
