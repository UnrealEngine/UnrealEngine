// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Emits the .pb.cc for a proto file, matching the FROZEN generated-code shape.
// For each message: SerializeTo, GetSerializedSize, MergeFrom, plus GetWhich<Name>Case().
//
// Every local variable and parameter in the generated bodies carries the "Pb_" prefix. Member names
// come from ToUpperCamel, which never emits '_', so no proto field name can collide with (or be
// shadowed by) a generated local.
//
// Wire behavior (matches libprotobuf):
//   * fields are written in field-number order (oneof members in place), so output is byte-identical
//     to protoc except map entries with a default key/value (skipped here, always written by
//     libprotobuf) and multi-entry map ordering;
//   * a known field received with an unexpected wire type is skipped as an unknown field; repeated
//     scalars accept both packed and unpacked encodings;
//   * repeated occurrences of a singular or oneof sub-message (and of a map entry's message value)
//     merge into the existing value instead of replacing it.

#include "UeCodeGenerator.h"

#include <algorithm>
#include <string>
#include <vector>

namespace ProtocGenUE
{
	using google::protobuf::FieldDescriptor;
	using google::protobuf::Descriptor;
	using google::protobuf::EnumDescriptor;
	using google::protobuf::FileDescriptor;
	using google::protobuf::OneofDescriptor;

	namespace
	{
		// ---- forward declarations (helpers are defined further below) ----
		std::string WriteFieldCall(const FieldDescriptor* Field, const std::string& Expr);
		std::string WriteMapEntryScalar(const FieldDescriptor* ScalarField, int EntryFieldNumber, const std::string& Expr);
		std::string WritePackedElement(const FieldDescriptor* Field, const std::string& Expr);
		std::string ScalarPayloadSize(const FieldDescriptor* Field, const std::string& Expr);
		std::string TaggedScalarSize(const FieldDescriptor* Field, const std::string& Expr);
		std::string TaggedScalarSizeLiteral(const FieldDescriptor* Field, const std::string& Expr, int FieldNum);
		std::string NonDefaultGuard(const FieldDescriptor* Field, const std::string& Member);

		// A scalar read: Decl declares and reads Pb_V from the reader (returning false on error),
		// Value is the expression that converts Pb_V to the member element type.
		struct FScalarRead
		{
			std::string Decl;
			std::string Value;
		};
		FScalarRead ScalarRead(const FieldDescriptor* Field, const std::string& Rdr);

		void EmitMapRead(const FieldDescriptor* Field, const std::string& Member, FCodeWriter& Out);
		void EmitRepeatedRead(const FieldDescriptor* Field, const std::string& Member, FCodeWriter& Out);
		void EmitOneofRead(const FieldDescriptor* Field, FCodeWriter& Out);
		void EmitOneofSize(const Descriptor* Msg, FCodeWriter& Out);

		std::string WireTypeExpr(const FieldDescriptor* Field)
		{
			return "EProtoWireType::" + WireTypeEnumerator(Field);
		}

		// Emits: if the wire type is not the expected one, skip the value as an unknown field and break.
		void EmitWireTypeGuard(const std::string& Rdr, const std::string& WtVar, const std::string& Expected, FCodeWriter& Out)
		{
			Out.Line("if (" + WtVar + " != " + Expected + ") { if (!" + Rdr + ".SkipField(" + WtVar + ")) { return false; } break; }");
		}

		// Fields in field-number order (protoc's serialization order).
		std::vector<const FieldDescriptor*> FieldsByNumber(const Descriptor* Msg)
		{
			std::vector<const FieldDescriptor*> Fields;
			for (int i = 0; i < Msg->field_count(); ++i)
			{
				Fields.push_back(Msg->field(i));
			}
			std::stable_sort(Fields.begin(), Fields.end(),
				[](const FieldDescriptor* A, const FieldDescriptor* B) { return A->number() < B->number(); });
			return Fields;
		}

		// 1-based TVariant index of a oneof member (index 0 is FEmptyVariantState).
		int OneofVariantIndex(const FieldDescriptor* Field)
		{
			return Field->index_in_oneof() + 1;
		}

		// =================================================================
		// SerializeTo
		// =================================================================
		void EmitSerializeTo(const Descriptor* Msg, const std::string& Struct, FCodeWriter& Out)
		{
			Out.Line("bool " + Struct + "::SerializeTo(FProtoWriter& Pb_W) const");
			Out.Line("{");
			Out.Indent();

			for (const FieldDescriptor* Field : FieldsByNumber(Msg))
			{
				const std::string Member = FieldMemberName(Field);

				// ---- oneof member: written in field-number position when it is the active case ----
				if (const OneofDescriptor* Oneof = Field->real_containing_oneof())
				{
					const std::string Variant = ToUpperCamel(Oneof->name());
					const std::string AltType = OneofAlternativeType(Field);
					const std::string Get = Variant + ".Get<" + AltType + ">()";
					const std::string Cond = "if (" + Variant + ".GetIndex() == " + std::to_string(OneofVariantIndex(Field)) + ")";
					if (Field->cpp_type() != FieldDescriptor::CPPTYPE_MESSAGE)
					{
						Out.Line(Cond + " { " + WriteFieldCall(Field, Get) + "; }");
					}
					else if (IsOneofAlternativeBoxed(Field))
					{
						// A boxed alternative may be selected but empty: it still encodes (as an empty message).
						Out.Line(Cond);
						Out.Line("{");
						Out.Indent();
						Out.Line("const " + AltType + "& Pb_Box = " + Get + ";");
						Out.Line("if (Pb_Box.IsSet()) { WriteProtoMessageField(Pb_W, " + FieldNumberConstName(Field) + ", Pb_Box.GetValue()); }");
						Out.Line("else { Pb_W.WriteTag(" + FieldNumberConstName(Field) + ", EProtoWireType::LengthDelimited); Pb_W.WriteVarint32(0u); }");
						Out.Outdent();
						Out.Line("}");
					}
					else
					{
						Out.Line(Cond + " { WriteProtoMessageField(Pb_W, " + FieldNumberConstName(Field) + ", " + Get + "); }");
					}
					continue;
				}

				// ---- map ----
				if (Field->is_map())
				{
					const FieldDescriptor* Key = Field->message_type()->map_key();
					const FieldDescriptor* Value = Field->message_type()->map_value();
					const std::string KeyType = ScalarElementType(Key);
					const std::string ValType = MapValueMemberType(Value);
					Out.Line("for (const TPair<" + KeyType + ", " + ValType + ">& Pb_Pair : " + Member + ")");
					Out.Line("{");
					Out.Indent();
					Out.Line("int32 Pb_EntrySize = 0;");
					Out.Line("if (" + NonDefaultGuard(Key, "Pb_Pair.Key") + ") { Pb_EntrySize += " + TaggedScalarSizeLiteral(Key, "Pb_Pair.Key", 1) + "; }");
					if (Value->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
					{
						Out.Line("const int32 Pb_ValSize = Pb_Pair.Value.GetValue().GetSerializedSize();");
						Out.Line("Pb_EntrySize += UE::Proto::TagSize(2) + UE::Proto::VarintSize((uint64)Pb_ValSize) + Pb_ValSize;");
					}
					else
					{
						Out.Line("if (" + NonDefaultGuard(Value, "Pb_Pair.Value") + ") { Pb_EntrySize += " + TaggedScalarSizeLiteral(Value, "Pb_Pair.Value", 2) + "; }");
					}
					Out.Line("Pb_W.WriteTag(" + FieldNumberConstName(Field) + ", EProtoWireType::LengthDelimited);");
					Out.Line("Pb_W.WriteVarint32((uint32)Pb_EntrySize);");
					Out.Line("if (" + NonDefaultGuard(Key, "Pb_Pair.Key") + ") { " + WriteMapEntryScalar(Key, 1, "Pb_Pair.Key") + "; }");
					if (Value->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
					{
						Out.Line("WriteProtoMessageField(Pb_W, 2, Pb_Pair.Value.GetValue());");
					}
					else
					{
						Out.Line("if (" + NonDefaultGuard(Value, "Pb_Pair.Value") + ") { " + WriteMapEntryScalar(Value, 2, "Pb_Pair.Value") + "; }");
					}
					Out.Outdent();
					Out.Line("}");
					continue;
				}

				// ---- repeated ----
				if (Field->is_repeated())
				{
					if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
					{
						const std::string ElemType = RepeatedElemMemberType(Field);
						Out.Line("for (const " + ElemType + "& Pb_E : " + Member + ") { WriteProtoMessageField(Pb_W, " + FieldNumberConstName(Field) + ", Pb_E.GetValue()); }");
					}
					else if (IsScalarPackable(Field))
					{
						const std::string ElemType = ScalarElementType(Field);
						Out.Line("if (" + Member + ".Num() > 0)");
						Out.Line("{");
						Out.Indent();
						Out.Line("int32 Pb_PayloadSize = 0;");
						Out.Line("for (" + ElemType + " Pb_V : " + Member + ") { Pb_PayloadSize += " + ScalarPayloadSize(Field, "Pb_V") + "; }");
						Out.Line("Pb_W.WriteTag(" + FieldNumberConstName(Field) + ", EProtoWireType::LengthDelimited);");
						Out.Line("Pb_W.WriteVarint32((uint32)Pb_PayloadSize);");
						Out.Line("for (" + ElemType + " Pb_V : " + Member + ") { " + WritePackedElement(Field, "Pb_V") + "; }");
						Out.Outdent();
						Out.Line("}");
					}
					else
					{
						// repeated string/bytes -> each element its own tagged field.
						const std::string ElemType = ScalarElementType(Field);
						Out.Line("for (const " + ElemType + "& Pb_E : " + Member + ") { " + WriteFieldCall(Field, "Pb_E") + "; }");
					}
					continue;
				}

				// ---- singular message (presence -> TProtoMessageBox) ----
				if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
				{
					Out.Line("if (" + Member + ".IsSet()) { WriteProtoMessageField(Pb_W, " + FieldNumberConstName(Field) + ", " + Member + ".GetValue()); }");
					continue;
				}

				// ---- explicit optional scalar (TOptional) ----
				if (Field->has_presence())
				{
					Out.Line("if (" + Member + ".IsSet()) { " + WriteFieldCall(Field, Member + ".GetValue()") + "; }");
					continue;
				}

				// ---- implicit-presence scalar ----
				Out.Line("if (" + NonDefaultGuard(Field, Member) + ") { " + WriteFieldCall(Field, Member) + "; }");
			}

			Out.Line("return true;");
			Out.Outdent();
			Out.Line("}");
			Out.Blank();
		}

		// =================================================================
		// GetSerializedSize
		// =================================================================
		void EmitGetSerializedSize(const Descriptor* Msg, const std::string& Struct, FCodeWriter& Out)
		{
			Out.Line("int32 " + Struct + "::GetSerializedSize() const");
			Out.Line("{");
			Out.Indent();
			Out.Line("int32 Pb_Size = 0;");

			for (int i = 0; i < Msg->field_count(); ++i)
			{
				const FieldDescriptor* Field = Msg->field(i);
				const std::string Member = FieldMemberName(Field);

				if (Field->real_containing_oneof() != nullptr)
				{
					continue;
				}

				if (Field->is_map())
				{
					const FieldDescriptor* Key = Field->message_type()->map_key();
					const FieldDescriptor* Value = Field->message_type()->map_value();
					const std::string KeyType = ScalarElementType(Key);
					const std::string ValType = MapValueMemberType(Value);
					Out.Line("for (const TPair<" + KeyType + ", " + ValType + ">& Pb_Pair : " + Member + ")");
					Out.Line("{");
					Out.Indent();
					Out.Line("int32 Pb_EntrySize = 0;");
					Out.Line("if (" + NonDefaultGuard(Key, "Pb_Pair.Key") + ") { Pb_EntrySize += " + TaggedScalarSizeLiteral(Key, "Pb_Pair.Key", 1) + "; }");
					if (Value->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
					{
						Out.Line("const int32 Pb_ValSize = Pb_Pair.Value.GetValue().GetSerializedSize();");
						Out.Line("Pb_EntrySize += UE::Proto::TagSize(2) + UE::Proto::VarintSize((uint64)Pb_ValSize) + Pb_ValSize;");
					}
					else
					{
						Out.Line("if (" + NonDefaultGuard(Value, "Pb_Pair.Value") + ") { Pb_EntrySize += " + TaggedScalarSizeLiteral(Value, "Pb_Pair.Value", 2) + "; }");
					}
					Out.Line("Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_EntrySize) + Pb_EntrySize;");
					Out.Outdent();
					Out.Line("}");
					continue;
				}

				if (Field->is_repeated())
				{
					if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
					{
						const std::string ElemType = RepeatedElemMemberType(Field);
						Out.Line("for (const " + ElemType + "& Pb_E : " + Member + ") { const int32 Pb_MsgSize = Pb_E.GetValue().GetSerializedSize(); Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_MsgSize) + Pb_MsgSize; }");
					}
					else if (IsScalarPackable(Field))
					{
						const std::string ElemType = ScalarElementType(Field);
						Out.Line("if (" + Member + ".Num() > 0)");
						Out.Line("{");
						Out.Indent();
						Out.Line("int32 Pb_PayloadSize = 0;");
						Out.Line("for (" + ElemType + " Pb_V : " + Member + ") { Pb_PayloadSize += " + ScalarPayloadSize(Field, "Pb_V") + "; }");
						Out.Line("Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_PayloadSize) + Pb_PayloadSize;");
						Out.Outdent();
						Out.Line("}");
					}
					else
					{
						const std::string ElemType = ScalarElementType(Field);
						Out.Line("for (const " + ElemType + "& Pb_E : " + Member + ") { Pb_Size += " + TaggedScalarSize(Field, "Pb_E") + "; }");
					}
					continue;
				}

				if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
				{
					Out.Line("if (" + Member + ".IsSet()) { const int32 Pb_MsgSize = " + Member + ".GetValue().GetSerializedSize(); Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_MsgSize) + Pb_MsgSize; }");
					continue;
				}

				if (Field->has_presence())
				{
					Out.Line("if (" + Member + ".IsSet()) { Pb_Size += " + TaggedScalarSize(Field, Member + ".GetValue()") + "; }");
					continue;
				}

				Out.Line("if (" + NonDefaultGuard(Field, Member) + ") { Pb_Size += " + TaggedScalarSize(Field, Member) + "; }");
			}

			EmitOneofSize(Msg, Out);

			Out.Line("return Pb_Size;");
			Out.Outdent();
			Out.Line("}");
			Out.Blank();
		}

		// =================================================================
		// MergeFrom
		// =================================================================
		void EmitMergeFrom(const Descriptor* Msg, const std::string& Struct, FCodeWriter& Out)
		{
			// Sub-messages are always read through FProtoReader::ReadMessage, which hands the sub-reader the
			// remaining recursion budget minus one and fails once it is exhausted, so nesting is bounded.
			Out.Line("bool " + Struct + "::MergeFrom(FProtoReader& Pb_R)");
			Out.Line("{");
			Out.Indent();

			// Zero-field message: emit a switch-free body that skips every (unknown) field.
			// A 'switch (Fn) { default: ... }' with no case labels is C4065 (warning-as-error).
			// oneof members count toward field_count(), so a oneof-only message still has cases.
			if (Msg->field_count() == 0)
			{
				Out.Line("uint32 Pb_Tag;");
				Out.Line("while (Pb_R.ReadTag(Pb_Tag))");
				Out.Line("{");
				Out.Indent();
				Out.Line("const EProtoWireType Pb_Wt = UE::Proto::TagWireType(Pb_Tag);");
				Out.Line("if (!Pb_R.SkipField(Pb_Wt)) { return false; }");
				Out.Outdent();
				Out.Line("}");
				Out.Line("return !Pb_R.HasError();");
				Out.Outdent();
				Out.Line("}");
				Out.Blank();
				return;
			}

			Out.Line("uint32 Pb_Tag;");
			Out.Line("while (Pb_R.ReadTag(Pb_Tag))");
			Out.Line("{");
			Out.Indent();
			Out.Line("const int32 Pb_Fn = UE::Proto::TagFieldNumber(Pb_Tag);");
			Out.Line("const EProtoWireType Pb_Wt = UE::Proto::TagWireType(Pb_Tag);");
			Out.Line("switch (Pb_Fn)");
			Out.Line("{");

			for (int i = 0; i < Msg->field_count(); ++i)
			{
				const FieldDescriptor* Field = Msg->field(i);
				const std::string Member = FieldMemberName(Field);

				Out.Line("case " + FieldNumberConstName(Field) + ":");
				Out.Line("{");
				Out.Indent();

				if (Field->real_containing_oneof() != nullptr)
				{
					EmitOneofRead(Field, Out);
				}
				else if (Field->is_map())
				{
					EmitMapRead(Field, Member, Out);
				}
				else if (Field->is_repeated())
				{
					EmitRepeatedRead(Field, Member, Out);
				}
				else if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
				{
					// Repeated occurrences of a singular sub-message merge (protobuf semantics).
					EmitWireTypeGuard("Pb_R", "Pb_Wt", "EProtoWireType::LengthDelimited", Out);
					Out.Line("FProtoReader Pb_Sub; if (!Pb_R.ReadMessage(Pb_Sub)) { return false; }");
					Out.Line("if (!" + Member + ".IsSet()) { " + Member + ".Emplace(); }");
					Out.Line("if (!" + Member + ".GetValue().MergeFrom(Pb_Sub)) { return false; }");
				}
				else
				{
					// Implicit-presence scalar or explicit optional (TOptional): both assign.
					EmitWireTypeGuard("Pb_R", "Pb_Wt", WireTypeExpr(Field), Out);
					const FScalarRead Read = ScalarRead(Field, "Pb_R");
					Out.Line(Read.Decl + " " + Member + " = " + Read.Value + ";");
				}

				Out.Line("break;");
				Out.Outdent();
				Out.Line("}");
			}

			Out.Line("default: if (!Pb_R.SkipField(Pb_Wt)) { return false; } break;");
			Out.Line("}");
			Out.Outdent();
			Out.Line("}");
			Out.Line("return !Pb_R.HasError();");
			Out.Outdent();
			Out.Line("}");
			Out.Blank();
		}

		// =================================================================
		// GetWhich<Name>Case accessors
		// =================================================================
		void EmitOneofAccessors(const Descriptor* Msg, const std::string& Struct, FCodeWriter& Out)
		{
			for (int o = 0; o < Msg->real_oneof_decl_count(); ++o)
			{
				const OneofDescriptor* Oneof = Msg->real_oneof_decl(o);
				const std::string OneofCamel = ToUpperCamel(Oneof->name());
				const std::string CaseEnum = "E" + OneofCamel + "Case";

				Out.Line(Struct + "::" + CaseEnum + " " + Struct + "::Get" + OneofCamel + "Case() const");
				Out.Line("{");
				Out.Indent();
				Out.Line("switch (" + OneofCamel + ".GetIndex())");
				Out.Line("{");
				for (int f = 0; f < Oneof->field_count(); ++f)
				{
					const FieldDescriptor* Field = Oneof->field(f);
					Out.Line("case " + std::to_string(f + 1) + ": return " + CaseEnum + "::" + ToUpperCamel(Field->name()) + ";");
				}
				Out.Line("default: return " + CaseEnum + "::NotSet;");
				Out.Line("}");
				Out.Outdent();
				Out.Line("}");
				Out.Blank();
			}
		}

		// =================================================================
		// Oneof size
		// =================================================================
		void EmitOneofSize(const Descriptor* Msg, FCodeWriter& Out)
		{
			for (int o = 0; o < Msg->real_oneof_decl_count(); ++o)
			{
				const OneofDescriptor* Oneof = Msg->real_oneof_decl(o);
				const std::string MemberName = ToUpperCamel(Oneof->name());
				Out.Line("switch (" + MemberName + ".GetIndex())");
				Out.Line("{");
				for (int f = 0; f < Oneof->field_count(); ++f)
				{
					const FieldDescriptor* Field = Oneof->field(f);
					const std::string AltType = OneofAlternativeType(Field);
					const std::string GetExpr = MemberName + ".Get<" + AltType + ">()";
					const std::string CaseLabel = "case " + std::to_string(f + 1) + ": ";
					if (Field->cpp_type() != FieldDescriptor::CPPTYPE_MESSAGE)
					{
						Out.Line(CaseLabel + "Pb_Size += " + TaggedScalarSize(Field, GetExpr) + "; break;");
					}
					else if (IsOneofAlternativeBoxed(Field))
					{
						Out.Line(CaseLabel + "{ const " + AltType + "& Pb_Box = " + GetExpr + "; const int32 Pb_MsgSize = Pb_Box.IsSet() ? Pb_Box.GetValue().GetSerializedSize() : 0; Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_MsgSize) + Pb_MsgSize; break; }");
					}
					else
					{
						Out.Line(CaseLabel + "{ const int32 Pb_MsgSize = " + GetExpr + ".GetSerializedSize(); Pb_Size += UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + UE::Proto::VarintSize((uint64)Pb_MsgSize) + Pb_MsgSize; break; }");
					}
				}
				Out.Line("default: break;");
				Out.Line("}");
			}
		}

		// =================================================================
		// Read helpers
		// =================================================================
		void EmitOneofRead(const FieldDescriptor* Field, FCodeWriter& Out)
		{
			const OneofDescriptor* Oneof = Field->real_containing_oneof();
			const std::string Variant = ToUpperCamel(Oneof->name());
			const std::string AltType = OneofAlternativeType(Field);

			EmitWireTypeGuard("Pb_R", "Pb_Wt", WireTypeExpr(Field), Out);

			if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
			{
				// Repeated occurrences of the active message alternative merge; switching cases starts fresh.
				Out.Line("FProtoReader Pb_Sub; if (!Pb_R.ReadMessage(Pb_Sub)) { return false; }");
				Out.Line("if (!" + Variant + ".IsType<" + AltType + ">()) { " + Variant + ".Emplace<" + AltType + ">(); }");
				if (IsOneofAlternativeBoxed(Field))
				{
					Out.Line(AltType + "& Pb_Box = " + Variant + ".Get<" + AltType + ">();");
					Out.Line("if (!Pb_Box.IsSet()) { Pb_Box.Emplace(); }");
					Out.Line("if (!Pb_Box.GetValue().MergeFrom(Pb_Sub)) { return false; }");
				}
				else
				{
					Out.Line("if (!" + Variant + ".Get<" + AltType + ">().MergeFrom(Pb_Sub)) { return false; }");
				}
				return;
			}
			const FScalarRead Read = ScalarRead(Field, "Pb_R");
			Out.Line(Read.Decl + " " + Variant + ".Set<" + AltType + ">(" + Read.Value + ");");
		}

		void EmitMapRead(const FieldDescriptor* Field, const std::string& Member, FCodeWriter& Out)
		{
			const FieldDescriptor* Key = Field->message_type()->map_key();
			const FieldDescriptor* Value = Field->message_type()->map_value();
			const std::string KeyType = ScalarElementType(Key);
			const std::string ValType = MapValueMemberType(Value);

			EmitWireTypeGuard("Pb_R", "Pb_Wt", "EProtoWireType::LengthDelimited", Out);
			Out.Line("FProtoReader Pb_Sub; if (!Pb_R.ReadMessage(Pb_Sub)) { return false; }");
			Out.Line(KeyType + " Pb_K{};");
			Out.Line(ValType + " Pb_Val{};");
			Out.Line("uint32 Pb_ET;");
			Out.Line("while (Pb_Sub.ReadTag(Pb_ET))");
			Out.Line("{");
			Out.Indent();
			Out.Line("const EProtoWireType Pb_EWt = UE::Proto::TagWireType(Pb_ET);");
			Out.Line("switch (UE::Proto::TagFieldNumber(Pb_ET))");
			Out.Line("{");
			// key = field 1
			Out.Line("case 1:");
			Out.Line("{");
			Out.Indent();
			EmitWireTypeGuard("Pb_Sub", "Pb_EWt", WireTypeExpr(Key), Out);
			{
				const FScalarRead Read = ScalarRead(Key, "Pb_Sub");
				Out.Line(Read.Decl + " Pb_K = " + Read.Value + ";");
			}
			Out.Line("break;");
			Out.Outdent();
			Out.Line("}");
			// value = field 2
			Out.Line("case 2:");
			Out.Line("{");
			Out.Indent();
			EmitWireTypeGuard("Pb_Sub", "Pb_EWt", WireTypeExpr(Value), Out);
			if (Value->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
			{
				Out.Line("FProtoReader Pb_VSub; if (!Pb_Sub.ReadMessage(Pb_VSub)) { return false; }");
				Out.Line("if (!Pb_Val.IsSet()) { Pb_Val.Emplace(); }");
				Out.Line("if (!Pb_Val.GetValue().MergeFrom(Pb_VSub)) { return false; }");
			}
			else
			{
				const FScalarRead Read = ScalarRead(Value, "Pb_Sub");
				Out.Line(Read.Decl + " Pb_Val = " + Read.Value + ";");
			}
			Out.Line("break;");
			Out.Outdent();
			Out.Line("}");
			Out.Line("default: if (!Pb_Sub.SkipField(Pb_EWt)) { return false; } break;");
			Out.Line("}");
			Out.Outdent();
			Out.Line("}");
			Out.Line("if (Pb_Sub.HasError()) { return false; }");
			if (Value->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
			{
				// proto3: a map entry that omits field 2 means a DEFAULT (empty) message value. Materialize
				// it so the stored box is never null (else reserialize would deref a null TUniquePtr).
				Out.Line("if (!Pb_Val.IsSet()) { Pb_Val.Emplace(); }");
			}
			// A later entry with the same key replaces the earlier one (protobuf semantics).
			Out.Line(Member + ".Add(MoveTemp(Pb_K), MoveTemp(Pb_Val));");
		}

		void EmitRepeatedRead(const FieldDescriptor* Field, const std::string& Member, FCodeWriter& Out)
		{
			if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
			{
				const std::string ElemType = RepeatedElemMemberType(Field);
				EmitWireTypeGuard("Pb_R", "Pb_Wt", "EProtoWireType::LengthDelimited", Out);
				Out.Line("FProtoReader Pb_Sub; if (!Pb_R.ReadMessage(Pb_Sub)) { return false; }");
				Out.Line(ElemType + " Pb_E; if (!Pb_E.Emplace().MergeFrom(Pb_Sub)) { return false; }");
				Out.Line(Member + ".Add(MoveTemp(Pb_E));");
				return;
			}

			if (IsScalarPackable(Field))
			{
				// Accept both packed (length-delimited) and unpacked (element wire type) forms; skip anything else.
				Out.Line("if (Pb_Wt == EProtoWireType::LengthDelimited)");
				Out.Line("{");
				Out.Indent();
				Out.Line("FProtoReader Pb_P; if (!Pb_R.ReadPackedArray(Pb_P)) { return false; }");
				Out.Line("while (!Pb_P.IsAtEnd())");
				Out.Line("{");
				Out.Indent();
				{
					const FScalarRead Read = ScalarRead(Field, "Pb_P");
					Out.Line(Read.Decl + " " + Member + ".Add(" + Read.Value + ");");
				}
				Out.Outdent();
				Out.Line("}");
				Out.Outdent();
				Out.Line("}");
				Out.Line("else if (Pb_Wt == " + WireTypeExpr(Field) + ")");
				Out.Line("{");
				Out.Indent();
				{
					const FScalarRead Read = ScalarRead(Field, "Pb_R");
					Out.Line(Read.Decl + " " + Member + ".Add(" + Read.Value + ");");
				}
				Out.Outdent();
				Out.Line("}");
				Out.Line("else if (!Pb_R.SkipField(Pb_Wt)) { return false; }");
				return;
			}

			// repeated string/bytes -> read one element, add.
			EmitWireTypeGuard("Pb_R", "Pb_Wt", "EProtoWireType::LengthDelimited", Out);
			const FScalarRead Read = ScalarRead(Field, "Pb_R");
			Out.Line(Read.Decl + " " + Member + ".Add(" + Read.Value + ");");
		}
	}

	// ---- helper bodies that need to be visible to the emitters above ----
	// (Kept in a second anonymous-namespace block; forward-declared at top.)
	namespace
	{
		std::string WriteFieldCall(const FieldDescriptor* Field, const std::string& Expr)
		{
			const std::string Fn = FieldNumberConstName(Field);
			switch (Field->type())
			{
			case FieldDescriptor::TYPE_INT32:    return "Pb_W.WriteInt32Field("    + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_INT64:    return "Pb_W.WriteInt64Field("    + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_UINT32:   return "Pb_W.WriteUInt32Field("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_UINT64:   return "Pb_W.WriteUInt64Field("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SINT32:   return "Pb_W.WriteSInt32Field("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SINT64:   return "Pb_W.WriteSInt64Field("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FIXED32:  return "Pb_W.WriteFixed32Field("  + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FIXED64:  return "Pb_W.WriteFixed64Field("  + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED32: return "Pb_W.WriteSFixed32Field(" + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED64: return "Pb_W.WriteSFixed64Field(" + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FLOAT:    return "Pb_W.WriteFloatField("    + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_DOUBLE:   return "Pb_W.WriteDoubleField("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_BOOL:     return "Pb_W.WriteBoolField("     + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_ENUM:     return "Pb_W.WriteEnumField("     + Fn + ", (int32)" + Expr + ")";
			case FieldDescriptor::TYPE_STRING:   return "Pb_W.WriteStringField("   + Fn + ", " + Expr + ")";
			case FieldDescriptor::TYPE_BYTES:    return "Pb_W.WriteBytesField("    + Fn + ", " + Expr + ")";
			default:                             return "/* unsupported scalar */";
			}
		}

		std::string WriteMapEntryScalar(const FieldDescriptor* ScalarField, int EntryFieldNumber, const std::string& Expr)
		{
			const std::string FnLit = std::to_string(EntryFieldNumber);
			switch (ScalarField->type())
			{
			case FieldDescriptor::TYPE_INT32:    return "Pb_W.WriteInt32Field("    + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_INT64:    return "Pb_W.WriteInt64Field("    + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_UINT32:   return "Pb_W.WriteUInt32Field("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_UINT64:   return "Pb_W.WriteUInt64Field("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SINT32:   return "Pb_W.WriteSInt32Field("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SINT64:   return "Pb_W.WriteSInt64Field("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FIXED32:  return "Pb_W.WriteFixed32Field("  + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FIXED64:  return "Pb_W.WriteFixed64Field("  + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED32: return "Pb_W.WriteSFixed32Field(" + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED64: return "Pb_W.WriteSFixed64Field(" + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_FLOAT:    return "Pb_W.WriteFloatField("    + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_DOUBLE:   return "Pb_W.WriteDoubleField("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_BOOL:     return "Pb_W.WriteBoolField("     + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_ENUM:     return "Pb_W.WriteEnumField("     + FnLit + ", (int32)" + Expr + ")";
			case FieldDescriptor::TYPE_STRING:   return "Pb_W.WriteStringField("   + FnLit + ", " + Expr + ")";
			case FieldDescriptor::TYPE_BYTES:    return "Pb_W.WriteBytesField("    + FnLit + ", " + Expr + ")";
			default:                             return "/* unsupported map scalar */";
			}
		}

		std::string WritePackedElement(const FieldDescriptor* Field, const std::string& Expr)
		{
			switch (Field->type())
			{
			case FieldDescriptor::TYPE_INT32:    return "Pb_W.WriteVarint64((uint64)(int64)" + Expr + ")";
			case FieldDescriptor::TYPE_INT64:    return "Pb_W.WriteVarint64((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_UINT32:   return "Pb_W.WriteVarint32((uint32)" + Expr + ")";
			case FieldDescriptor::TYPE_UINT64:   return "Pb_W.WriteVarint64((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_SINT32:   return "Pb_W.WriteZigZag32(" + Expr + ")";
			case FieldDescriptor::TYPE_SINT64:   return "Pb_W.WriteZigZag64(" + Expr + ")";
			case FieldDescriptor::TYPE_BOOL:     return "Pb_W.WriteBool(" + Expr + ")";
			case FieldDescriptor::TYPE_ENUM:     return "Pb_W.WriteVarint64((uint64)(int64)(int32)" + Expr + ")";
			case FieldDescriptor::TYPE_FIXED32:  return "Pb_W.WriteFixed32((uint32)" + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED32: return "Pb_W.WriteFixed32((uint32)" + Expr + ")";
			case FieldDescriptor::TYPE_FLOAT:    return "Pb_W.WriteFloat(" + Expr + ")";
			case FieldDescriptor::TYPE_FIXED64:  return "Pb_W.WriteFixed64((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_SFIXED64: return "Pb_W.WriteFixed64((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_DOUBLE:   return "Pb_W.WriteDouble(" + Expr + ")";
			default:                             return "/* unsupported packed element */";
			}
		}

		std::string ScalarPayloadSize(const FieldDescriptor* Field, const std::string& Expr)
		{
			switch (Field->type())
			{
			case FieldDescriptor::TYPE_INT32:
				return "UE::Proto::VarintSize((uint64)(int64)" + Expr + ")";
			case FieldDescriptor::TYPE_INT64:
				return "UE::Proto::VarintSize((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_UINT32:
				return "UE::Proto::VarintSize((uint64)(uint32)" + Expr + ")";
			case FieldDescriptor::TYPE_UINT64:
				return "UE::Proto::VarintSize((uint64)" + Expr + ")";
			case FieldDescriptor::TYPE_SINT32:
				return "UE::Proto::VarintSize((uint64)UE::Proto::ZigZagEncode32(" + Expr + "))";
			case FieldDescriptor::TYPE_SINT64:
				return "UE::Proto::VarintSize(UE::Proto::ZigZagEncode64(" + Expr + "))";
			case FieldDescriptor::TYPE_BOOL:
				return "1";
			case FieldDescriptor::TYPE_ENUM:
				return "UE::Proto::VarintSize((uint64)(int64)(int32)" + Expr + ")";
			case FieldDescriptor::TYPE_FIXED32:
			case FieldDescriptor::TYPE_SFIXED32:
			case FieldDescriptor::TYPE_FLOAT:
				return "4";
			case FieldDescriptor::TYPE_FIXED64:
			case FieldDescriptor::TYPE_SFIXED64:
			case FieldDescriptor::TYPE_DOUBLE:
				return "8";
			case FieldDescriptor::TYPE_STRING:
				return "(UE::Proto::VarintSize((uint64)FTCHARToUTF8(*" + Expr + ").Length()) + FTCHARToUTF8(*" + Expr + ").Length())";
			case FieldDescriptor::TYPE_BYTES:
				return "(UE::Proto::VarintSize((uint64)" + Expr + ".Num()) + " + Expr + ".Num())";
			default:
				return "0";
			}
		}

		std::string TaggedScalarSize(const FieldDescriptor* Field, const std::string& Expr)
		{
			return "UE::Proto::TagSize(" + FieldNumberConstName(Field) + ") + " + ScalarPayloadSize(Field, Expr);
		}

		// Map entry key/value are synthetic fields whose tags are always 1 and 2 (no generated
		// FieldNumber_* constant exists for them), so size them against a literal field number.
		std::string TaggedScalarSizeLiteral(const FieldDescriptor* Field, const std::string& Expr, int FieldNum)
		{
			return "UE::Proto::TagSize(" + std::to_string(FieldNum) + ") + " + ScalarPayloadSize(Field, Expr);
		}

		std::string NonDefaultGuard(const FieldDescriptor* Field, const std::string& Member)
		{
			switch (Field->cpp_type())
			{
			case FieldDescriptor::CPPTYPE_INT32:
			case FieldDescriptor::CPPTYPE_INT64:
			case FieldDescriptor::CPPTYPE_UINT32:
			case FieldDescriptor::CPPTYPE_UINT64:
				return Member + " != 0";
			case FieldDescriptor::CPPTYPE_FLOAT:
				return Member + " != 0.f";
			case FieldDescriptor::CPPTYPE_DOUBLE:
				return Member + " != 0.0";
			case FieldDescriptor::CPPTYPE_BOOL:
				return Member;
			case FieldDescriptor::CPPTYPE_ENUM:
				return "(int32)" + Member + " != 0";
			case FieldDescriptor::CPPTYPE_STRING:
				return Field->type() == FieldDescriptor::TYPE_BYTES
					? (Member + ".Num() > 0")
					: ("!" + Member + ".IsEmpty()");
			default:
				return Member;
			}
		}

		FScalarRead ScalarRead(const FieldDescriptor* Field, const std::string& Rdr)
		{
			auto Make = [&Rdr](const std::string& DeclType, const std::string& ReadFn, const std::string& Value)
			{
				return FScalarRead{ DeclType + " Pb_V; if (!" + Rdr + "." + ReadFn + "(Pb_V)) { return false; }", Value };
			};
			switch (Field->type())
			{
			case FieldDescriptor::TYPE_INT32:    return Make("uint32", "ReadVarint32", "(int32)Pb_V");
			case FieldDescriptor::TYPE_INT64:    return Make("uint64", "ReadVarint64", "(int64)Pb_V");
			case FieldDescriptor::TYPE_UINT32:   return Make("uint32", "ReadVarint32", "Pb_V");
			case FieldDescriptor::TYPE_UINT64:   return Make("uint64", "ReadVarint64", "Pb_V");
			case FieldDescriptor::TYPE_SINT32:   return Make("int32", "ReadZigZag32", "Pb_V");
			case FieldDescriptor::TYPE_SINT64:   return Make("int64", "ReadZigZag64", "Pb_V");
			case FieldDescriptor::TYPE_FIXED32:  return Make("uint32", "ReadFixed32", "Pb_V");
			case FieldDescriptor::TYPE_SFIXED32: return Make("uint32", "ReadFixed32", "(int32)Pb_V");
			case FieldDescriptor::TYPE_FIXED64:  return Make("uint64", "ReadFixed64", "Pb_V");
			case FieldDescriptor::TYPE_SFIXED64: return Make("uint64", "ReadFixed64", "(int64)Pb_V");
			case FieldDescriptor::TYPE_FLOAT:    return Make("float", "ReadFloat", "Pb_V");
			case FieldDescriptor::TYPE_DOUBLE:   return Make("double", "ReadDouble", "Pb_V");
			case FieldDescriptor::TYPE_BOOL:     return Make("bool", "ReadBool", "Pb_V");
			// proto3 enums are open: keep unknown values (the enum's underlying type is int32).
			case FieldDescriptor::TYPE_ENUM:     return Make("uint32", "ReadVarint32", "(" + QualifiedEnumName(Field->enum_type()) + ")(int32)Pb_V");
			case FieldDescriptor::TYPE_STRING:   return Make("FString", "ReadString", "MoveTemp(Pb_V)");
			case FieldDescriptor::TYPE_BYTES:    return Make("TArray<uint8>", "ReadBytes", "MoveTemp(Pb_V)");
			default:                             return FScalarRead{ "/* unsupported scalar */", "{}" };
			}
		}
	}

	void GenerateSource(const FileDescriptor* File, FCodeWriter& Out)
	{
		Out.Line("// Generated by protoc-gen-ue. DO NOT EDIT.");
		Out.Line("// Source: " + std::string(File->name()));
		Out.Line("#include \"" + HeaderIncludePath(File) + "\"");
		Out.Line("#include \"ProtoCore/ProtoWriter.h\"");
		Out.Line("#include \"ProtoCore/ProtoReader.h\"");
		Out.Blank();

		const std::string Namespace = PackageToNamespace(File->package());
		if (!Namespace.empty())
		{
			Out.Line("namespace " + Namespace);
			Out.Line("{");
		}

		std::vector<const Descriptor*> Messages;
		struct FLocal
		{
			static void Collect(const Descriptor* M, std::vector<const Descriptor*>& V)
			{
				if (M->options().map_entry()) { return; }
				V.push_back(M);
				for (int i = 0; i < M->nested_type_count(); ++i) { Collect(M->nested_type(i), V); }
			}
		};
		for (int i = 0; i < File->message_type_count(); ++i)
		{
			FLocal::Collect(File->message_type(i), Messages);
		}

		for (const Descriptor* Msg : Messages)
		{
			const std::string Struct = MessageStructName(Msg);
			Out.Line("// --- " + Struct + " ---");
			EmitSerializeTo(Msg, Struct, Out);
			EmitGetSerializedSize(Msg, Struct, Out);
			EmitMergeFrom(Msg, Struct, Out);
			EmitOneofAccessors(Msg, Struct, Out);
		}

		if (!Namespace.empty())
		{
			Out.Line("} // namespace " + Namespace);
		}
	}
}
