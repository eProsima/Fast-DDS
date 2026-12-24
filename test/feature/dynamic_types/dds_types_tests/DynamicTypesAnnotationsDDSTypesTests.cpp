// Copyright 2024 Proyectos y Sistemas de Mantenimiento SL (eProsima).
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <string>

#include <gtest/gtest.h>

#include "../DynamicTypesDDSTypesTest.hpp"
#include "../../../dds-types-test/helpers/basic_inner_types.hpp"
#include "../../../dds-types-test/annotationsPubSubTypes.hpp"
#include "../../../dds-types-test/annotationsTypeObjectSupport.hpp"
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/xtypes/dynamic_types/AnnotationDescriptor.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicData.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicDataFactory.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicType.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicTypeBuilder.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicTypeBuilderFactory.hpp>
#include <fastdds/dds/xtypes/dynamic_types/MemberDescriptor.hpp>
#include <fastdds/dds/xtypes/dynamic_types/TypeDescriptor.hpp>
#include <fastdds/dds/xtypes/dynamic_types/Types.hpp>
#include <fastdds/dds/xtypes/type_representation/ITypeObjectRegistry.hpp>
#include <fastdds/dds/xtypes/type_representation/TypeObject.hpp>
#include <fastdds/dds/xtypes/type_representation/TypeObjectUtils.hpp>

constexpr const char* var_basic_short_name = "var_basic_short";
constexpr const char* basic_annotations_member_name = "basic_annotations_member";

namespace eprosima {
namespace fastdds {
namespace dds {

TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_AnnotatedStruct)
{
    DynamicTypeBuilderFactory::_ref_type factory {DynamicTypeBuilderFactory::get_instance()};

    TypeDescriptor::_ref_type type_descriptor {traits<TypeDescriptor>::make_shared()};
    type_descriptor->kind(TK_STRUCTURE);
    type_descriptor->name("AnnotatedStruct");
    DynamicTypeBuilder::_ref_type type_builder {factory->create_type(type_descriptor)};
    ASSERT_TRUE(type_builder);

    AnnotationDescriptor::_ref_type annotation_descriptor {traits<AnnotationDescriptor>::make_shared()};
    TypeDescriptor::_ref_type annotation_type {traits<TypeDescriptor>::make_shared()};
    annotation_type->kind(TK_ANNOTATION);
    annotation_type->name("AnnotationTest");
    DynamicTypeBuilder::_ref_type annotation_builder {factory->create_type(annotation_type)};

    MemberDescriptor::_ref_type annotation_parameter {traits<MemberDescriptor>::make_shared()};
    annotation_parameter->name("var_short");
    annotation_parameter->type(factory->get_primitive_type(TK_INT16));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_ushort");
    annotation_parameter->type(factory->get_primitive_type(TK_UINT16));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_long");
    annotation_parameter->type(factory->get_primitive_type(TK_INT32));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_ulong");
    annotation_parameter->type(factory->get_primitive_type(TK_UINT32));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_longlong");
    annotation_parameter->type(factory->get_primitive_type(TK_INT64));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_ulonglong");
    annotation_parameter->type(factory->get_primitive_type(TK_UINT64));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_float");
    annotation_parameter->type(factory->get_primitive_type(TK_FLOAT32));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_double");
    annotation_parameter->type(factory->get_primitive_type(TK_FLOAT64));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_boolean");
    annotation_parameter->type(factory->get_primitive_type(TK_BOOLEAN));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_octet");
    annotation_parameter->type(factory->get_primitive_type(TK_BYTE));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_char8");
    annotation_parameter->type(factory->get_primitive_type(TK_CHAR8));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_char16");
    annotation_parameter->type(factory->get_primitive_type(TK_CHAR16));
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_string");
    annotation_parameter->type(factory->create_string_type(static_cast<uint32_t>(LENGTH_UNLIMITED))->build());
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_wstring");
    annotation_parameter->type(factory->create_wstring_type(static_cast<uint32_t>(LENGTH_UNLIMITED))->build());
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("enum_value");
    TypeDescriptor::_ref_type enum_type_descriptor {traits<TypeDescriptor>::make_shared()};
    enum_type_descriptor->name("InnerEnumHelper");
    enum_type_descriptor->kind(TK_ENUM);
    DynamicTypeBuilder::_ref_type enum_builder {factory->create_type(enum_type_descriptor)};
    MemberDescriptor::_ref_type enum_literal {traits<MemberDescriptor>::make_shared()};
    enum_literal->type(factory->get_primitive_type(TK_UINT32));
    enum_literal->name("ONE");
    enum_builder->add_member(enum_literal);
    enum_literal = traits<MemberDescriptor>::make_shared();
    enum_literal->type(factory->get_primitive_type(TK_UINT32));
    enum_literal->name("TWO");
    enum_builder->add_member(enum_literal);
    DynamicType::_ref_type enum_type {enum_builder->build()};
    annotation_parameter->type(enum_type);
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("enum_default_value");
    annotation_parameter->type(enum_type);
    annotation_parameter->default_value("TWO");
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_string_10");
    TypeDescriptor::_ref_type alias_type_descriptor {traits<TypeDescriptor>::make_shared()};
    alias_type_descriptor->kind(TK_ALIAS);
    alias_type_descriptor->name("Inner_alias_bounded_string_helper");
    alias_type_descriptor->base_type(factory->create_string_type(10)->build());
    DynamicType::_ref_type alias_type {factory->create_type(alias_type_descriptor)->build()};
    annotation_parameter->type(alias_type);
    annotation_builder->add_member(annotation_parameter);
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("var_default_string_10");
    annotation_parameter->type(alias_type);
    annotation_parameter->default_value("Hello");
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    // There is no official support in the STL to convert from wstring to string.
    /*
       annotation_parameter->name("var_wstring_alias");
       alias_type_descriptor = traits<TypeDescriptor>::make_shared();
       alias_type_descriptor->kind(TK_ALIAS);
       alias_type_descriptor->name("Inner_alias_bounded_wstring_helper");
       alias_type_descriptor->base_type(factory->create_wstring_type(10)->build());
       annotation_parameter->type(factory->create_type(alias_type_descriptor)->build());
       annotation_builder->add_member(annotation_parameter);
     */

    annotation_descriptor->type(annotation_builder->build());
    annotation_descriptor->set_value("var_short", std::to_string(1));
    annotation_descriptor->set_value("var_ushort", std::to_string(1));
    annotation_descriptor->set_value("var_long", std::to_string(1));
    annotation_descriptor->set_value("var_ulong", std::to_string(1));
    annotation_descriptor->set_value("var_longlong", std::to_string(1));
    annotation_descriptor->set_value("var_ulonglong", std::to_string(1));
    annotation_descriptor->set_value("var_float", std::to_string(1));
    annotation_descriptor->set_value("var_double", std::to_string(1));
    annotation_descriptor->set_value("var_boolean", std::to_string(true));
    annotation_descriptor->set_value("var_octet", std::to_string(0));
    annotation_descriptor->set_value("var_char8", std::to_string('a'));
    annotation_descriptor->set_value("var_char16", std::to_string(L'a'));
    annotation_descriptor->set_value("var_string", "a");
    // There is no official support in the STL to convert from wstring to string.
    // annotation_descriptor->set_value("var_wstring", L"a");
    annotation_descriptor->set_value("enum_value", "ONE");

    type_builder->apply_annotation(annotation_descriptor);
    DynamicType::_ref_type struct_type {type_builder->build()};

    DynamicData::_ref_type data {DynamicDataFactory::get_instance()->create_data(struct_type)};
    ASSERT_TRUE(data);

    for (auto encoding : encodings)
    {
        AnnotatedStruct struct_data;
        TypeSupport static_pubsubType {new AnnotatedStructPubSubType()};
        check_serialization_deserialization(struct_type, data, encoding, struct_data, static_pubsubType);
    }

    // Dynamic Language Binding does not currently support wchar and wstring parameters.

    EXPECT_EQ(DynamicDataFactory::get_instance()->delete_data(data), RETCODE_OK);
}

TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_EmptyAnnotatedStruct)
{
    DynamicTypeBuilderFactory::_ref_type factory {DynamicTypeBuilderFactory::get_instance()};

    TypeDescriptor::_ref_type type_descriptor {traits<TypeDescriptor>::make_shared()};
    type_descriptor->kind(TK_STRUCTURE);
    type_descriptor->name("EmptyAnnotatedStruct");
    DynamicTypeBuilder::_ref_type type_builder {factory->create_type(type_descriptor)};
    ASSERT_TRUE(type_builder);

    AnnotationDescriptor::_ref_type annotation_descriptor {traits<AnnotationDescriptor>::make_shared()};
    TypeDescriptor::_ref_type annotation_type {traits<TypeDescriptor>::make_shared()};
    annotation_type->kind(TK_ANNOTATION);
    annotation_type->name("EmptyAnnotationTest");
    DynamicTypeBuilder::_ref_type annotation_builder {factory->create_type(annotation_type)};
    annotation_descriptor->type(annotation_builder->build());

    type_builder->apply_annotation(annotation_descriptor);
    DynamicType::_ref_type struct_type {type_builder->build()};

    DynamicData::_ref_type data {DynamicDataFactory::get_instance()->create_data(struct_type)};
    ASSERT_TRUE(data);

    for (auto encoding : encodings)
    {
        EmptyAnnotatedStruct struct_data;
        TypeSupport static_pubsubType {new EmptyAnnotatedStructPubSubType()};
        check_serialization_deserialization(struct_type, data, encoding, struct_data, static_pubsubType);
    }

    xtypes::TypeIdentifierPair static_type_ids;
    register_EmptyAnnotatedStruct_type_identifier(static_type_ids);
    check_typeobject_registry(struct_type, static_type_ids);

    EXPECT_EQ(DynamicDataFactory::get_instance()->delete_data(data), RETCODE_OK);
}

TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_BasicAnnotationsTest)
{
    DynamicTypeBuilderFactory::_ref_type factory {DynamicTypeBuilderFactory::get_instance()};

    TypeDescriptor::_ref_type type_descriptor {traits<TypeDescriptor>::make_shared()};
    type_descriptor->kind(TK_STRUCTURE);
    type_descriptor->name("BasicAnnotationsStruct");
    DynamicTypeBuilder::_ref_type type_builder {factory->create_type(type_descriptor)};
    ASSERT_TRUE(type_builder);

    AnnotationDescriptor::_ref_type annotation_descriptor {traits<AnnotationDescriptor>::make_shared()};
    TypeDescriptor::_ref_type annotation_type {traits<TypeDescriptor>::make_shared()};
    annotation_type->kind(TK_ANNOTATION);
    annotation_type->name("BasicAnnotationsTest");
    DynamicTypeBuilder::_ref_type annotation_builder {factory->create_type(annotation_type)};

    MemberDescriptor::_ref_type annotation_parameter {traits<MemberDescriptor>::make_shared()};
    annotation_parameter->name(var_basic_short_name);
    annotation_parameter->type(factory->get_primitive_type(TK_INT16));
    annotation_builder->add_member(annotation_parameter);

    annotation_descriptor->type(annotation_builder->build());
    annotation_descriptor->set_value(var_basic_short_name, std::to_string(1));

    type_builder->apply_annotation(annotation_descriptor);

    MemberDescriptor::_ref_type member_descriptor {traits<MemberDescriptor>::make_shared()};
    member_descriptor->name(basic_annotations_member_name);
    member_descriptor->type(DynamicTypeBuilderFactory::get_instance()->get_primitive_type(TK_INT16));
    type_builder->add_member(member_descriptor);
    type_builder->apply_annotation_to_member(0, annotation_descriptor);

    DynamicType::_ref_type struct_type {type_builder->build()};

    DynamicData::_ref_type data {DynamicDataFactory::get_instance()->create_data(struct_type)};
    ASSERT_TRUE(data);

    for (auto encoding : encodings)
    {
        BasicAnnotationsStruct struct_data;
        TypeSupport static_pubsubType {new BasicAnnotationsStructPubSubType()};
        check_serialization_deserialization(struct_type, data, encoding, struct_data, static_pubsubType);
    }

    xtypes::TypeIdentifierPair static_type_ids;
    register_BasicAnnotationsStruct_type_identifier(static_type_ids);
    check_typeobject_registry(struct_type, static_type_ids);

    EXPECT_EQ(DynamicDataFactory::get_instance()->delete_data(data), RETCODE_OK);
}

// Regression test: custom annotations with enumeration parameters must survive the conversion
// DynamicType -> TypeObject -> DynamicType.
TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_EnumParameterAnnotationTypeObjectRoundTrip)
{
    DynamicTypeBuilderFactory::_ref_type factory {DynamicTypeBuilderFactory::get_instance()};

    TypeDescriptor::_ref_type enum_type_descriptor {traits<TypeDescriptor>::make_shared()};
    enum_type_descriptor->kind(TK_ENUM);
    enum_type_descriptor->name("EnumAnnotationParameterHelper");
    DynamicTypeBuilder::_ref_type enum_builder {factory->create_type(enum_type_descriptor)};
    MemberDescriptor::_ref_type enum_literal {traits<MemberDescriptor>::make_shared()};
    enum_literal->type(factory->get_primitive_type(TK_INT32));
    enum_literal->name("LOW");
    ASSERT_EQ(RETCODE_OK, enum_builder->add_member(enum_literal));
    enum_literal = traits<MemberDescriptor>::make_shared();
    enum_literal->type(factory->get_primitive_type(TK_INT32));
    enum_literal->name("HIGH");
    ASSERT_EQ(RETCODE_OK, enum_builder->add_member(enum_literal));
    enum_literal = traits<MemberDescriptor>::make_shared();
    enum_literal->type(factory->get_primitive_type(TK_INT32));
    enum_literal->name("CRITICAL");
    enum_literal->literal_value("10");
    ASSERT_EQ(RETCODE_OK, enum_builder->add_member(enum_literal));
    DynamicType::_ref_type enum_type {enum_builder->build()};
    ASSERT_TRUE(enum_type);

    TypeDescriptor::_ref_type annotation_type {traits<TypeDescriptor>::make_shared()};
    annotation_type->kind(TK_ANNOTATION);
    annotation_type->name("EnumParameterAnnotation");
    DynamicTypeBuilder::_ref_type annotation_builder {factory->create_type(annotation_type)};
    // TypeObject sorts the annotation parameters by name. Add them in that order to be able to compare the types.
    MemberDescriptor::_ref_type annotation_parameter {traits<MemberDescriptor>::make_shared()};
    annotation_parameter->name("default_level");
    annotation_parameter->type(enum_type);
    annotation_parameter->default_value("HIGH");
    ASSERT_EQ(RETCODE_OK, annotation_builder->add_member(annotation_parameter));
    annotation_parameter = traits<MemberDescriptor>::make_shared();
    annotation_parameter->name("level");
    annotation_parameter->type(enum_type);
    ASSERT_EQ(RETCODE_OK, annotation_builder->add_member(annotation_parameter));

    AnnotationDescriptor::_ref_type type_annotation {traits<AnnotationDescriptor>::make_shared()};
    type_annotation->type(annotation_builder->build());
    type_annotation->set_value("level", "CRITICAL");
    AnnotationDescriptor::_ref_type member_annotation {traits<AnnotationDescriptor>::make_shared()};
    member_annotation->type(type_annotation->type());
    member_annotation->set_value("level", "HIGH");

    TypeDescriptor::_ref_type type_descriptor {traits<TypeDescriptor>::make_shared()};
    type_descriptor->kind(TK_STRUCTURE);
    type_descriptor->name("EnumAnnotatedStruct");
    DynamicTypeBuilder::_ref_type type_builder {factory->create_type(type_descriptor)};
    ASSERT_TRUE(type_builder);
    ASSERT_EQ(RETCODE_OK, type_builder->apply_annotation(type_annotation));
    MemberDescriptor::_ref_type member_descriptor {traits<MemberDescriptor>::make_shared()};
    member_descriptor->name("var_long");
    member_descriptor->type(factory->get_primitive_type(TK_INT32));
    ASSERT_EQ(RETCODE_OK, type_builder->add_member(member_descriptor));
    ASSERT_EQ(RETCODE_OK, type_builder->apply_annotation_to_member(0, member_annotation));
    DynamicType::_ref_type struct_type {type_builder->build()};
    ASSERT_TRUE(struct_type);

    xtypes::TypeIdentifierPair type_ids;
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().
                    register_typeobject_w_dynamic_type(struct_type, type_ids));
    bool ec {false};
    xtypes::TypeObject type_object;
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().get_type_object(
                xtypes::TypeObjectUtils::retrieve_complete_type_identifier(type_ids, ec), type_object));

    // Enumeration values are transmitted as the literal value, not as the literal index.
    const xtypes::CompleteStructType& complete_struct {type_object.complete().struct_type()};
    ASSERT_TRUE(complete_struct.header().detail().ann_custom().has_value());
    const xtypes::AppliedAnnotation& applied_type_annotation {
        complete_struct.header().detail().ann_custom().value().at(0)};
    ASSERT_TRUE(applied_type_annotation.param_seq().has_value());
    EXPECT_EQ(10, applied_type_annotation.param_seq().value().at(0).value().enumerated_value());
    ASSERT_TRUE(complete_struct.member_seq().at(0).detail().ann_custom().has_value());
    const xtypes::AppliedAnnotation& applied_member_annotation {
        complete_struct.member_seq().at(0).detail().ann_custom().value().at(0)};
    ASSERT_TRUE(applied_member_annotation.param_seq().has_value());
    EXPECT_EQ(1, applied_member_annotation.param_seq().value().at(0).value().enumerated_value());

    // Parameters without default value take the first literal.
    xtypes::TypeObject annotation_type_object;
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().get_type_object(
                applied_type_annotation.annotation_typeid(), annotation_type_object));
    const xtypes::CompleteAnnotationParameterSeq& parameters {
        annotation_type_object.complete().annotation_type().member_seq()};
    ASSERT_EQ(2u, parameters.size());
    for (const xtypes::CompleteAnnotationParameter& parameter : parameters)
    {
        EXPECT_EQ(parameter.name().to_string() == "level" ? 0 : 1, parameter.default_value().enumerated_value());
    }

    DynamicTypeBuilder::_ref_type builder {factory->create_type_w_type_object(type_object)};
    ASSERT_TRUE(builder);
    EXPECT_TRUE(builder->equals(struct_type));
}

/**
 * @brief Register a struct TypeObject with an applied annotation that cannot be converted into a DynamicType.
 * The types are registered only the first time.
 *
 * @param [out] struct_type_id Complete TypeIdentifier of the registered struct.
 */
static void register_invalid_annotated_struct(
        xtypes::TypeIdentifier& struct_type_id)
{
    bool ec {false};
    xtypes::TypeIdentifierPair struct_type_ids;
    if (RETCODE_OK == DomainParticipantFactory::get_instance()->type_object_registry().get_type_identifiers(
                "InvalidAnnotatedStruct", struct_type_ids))
    {
        struct_type_id = xtypes::TypeObjectUtils::retrieve_complete_type_identifier(struct_type_ids, ec);
        return;
    }

    DynamicTypeBuilderFactory::_ref_type factory {DynamicTypeBuilderFactory::get_instance()};

    TypeDescriptor::_ref_type enum_type_descriptor {traits<TypeDescriptor>::make_shared()};
    enum_type_descriptor->kind(TK_ENUM);
    enum_type_descriptor->name("InvalidAnnotationEnumHelper");
    DynamicTypeBuilder::_ref_type enum_builder {factory->create_type(enum_type_descriptor)};
    MemberDescriptor::_ref_type enum_literal {traits<MemberDescriptor>::make_shared()};
    enum_literal->type(factory->get_primitive_type(TK_INT32));
    enum_literal->name("ONLY_LITERAL");
    ASSERT_EQ(RETCODE_OK, enum_builder->add_member(enum_literal));
    xtypes::TypeIdentifierPair enum_type_ids;
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().
                    register_typeobject_w_dynamic_type(enum_builder->build(), enum_type_ids));
    const xtypes::TypeIdentifier& enum_type_id {xtypes::TypeObjectUtils::retrieve_complete_type_identifier(
                                                    enum_type_ids, ec)};

    // The default value of the parameter does not correspond to any literal of the enumeration.
    xtypes::CompleteAnnotationParameterSeq parameters;
    xtypes::TypeObjectUtils::add_complete_annotation_parameter(parameters,
            xtypes::TypeObjectUtils::build_complete_annotation_parameter(
                xtypes::TypeObjectUtils::build_common_annotation_parameter(0, enum_type_id), "level",
                xtypes::TypeObjectUtils::build_annotation_parameter_value_enum(7)));
    xtypes::TypeIdentifierPair annotation_type_ids;
    ASSERT_EQ(RETCODE_OK, xtypes::TypeObjectUtils::build_and_register_annotation_type_object(
                xtypes::TypeObjectUtils::build_complete_annotation_type(0,
                xtypes::TypeObjectUtils::build_complete_annotation_header("InvalidEnumParameterAnnotation"),
                parameters), "InvalidEnumParameterAnnotation", annotation_type_ids));

    xtypes::AppliedAnnotationSeq applied_annotations;
    xtypes::TypeObjectUtils::add_applied_annotation(applied_annotations,
            xtypes::TypeObjectUtils::build_applied_annotation(
                xtypes::TypeObjectUtils::retrieve_complete_type_identifier(annotation_type_ids, ec),
                eprosima::fastcdr::optional<xtypes::AppliedAnnotationParameterSeq>()));
    ASSERT_EQ(RETCODE_OK, xtypes::TypeObjectUtils::build_and_register_struct_type_object(
                xtypes::TypeObjectUtils::build_complete_struct_type(
                    xtypes::TypeObjectUtils::build_struct_type_flag(xtypes::ExtensibilityKind::APPENDABLE, false,
                    false),
                    xtypes::TypeObjectUtils::build_complete_struct_header(xtypes::TypeIdentifier(),
                    xtypes::TypeObjectUtils::build_complete_type_detail(
                        eprosima::fastcdr::optional<xtypes::AppliedBuiltinTypeAnnotations>(),
                        applied_annotations, "InvalidAnnotatedStruct")),
                    xtypes::CompleteStructMemberSeq()), "InvalidAnnotatedStruct", struct_type_ids));
    struct_type_id = xtypes::TypeObjectUtils::retrieve_complete_type_identifier(struct_type_ids, ec);
}

/**
 * @brief Register a struct TypeObject with a single member and retrieve it from the TypeObjectRegistry.
 *
 * @param [in] type_name Name of the struct.
 * @param [in] member_type_id TypeIdentifier of the struct member.
 * @param [out] type_object Registered TypeObject.
 */
static void register_struct_with_member(
        const std::string& type_name,
        const xtypes::TypeIdentifier& member_type_id,
        xtypes::TypeObject& type_object)
{
    xtypes::CompleteStructMemberSeq members;
    xtypes::TypeObjectUtils::add_complete_struct_member(members,
            xtypes::TypeObjectUtils::build_complete_struct_member(
                xtypes::TypeObjectUtils::build_common_struct_member(0,
                xtypes::TypeObjectUtils::build_struct_member_flag(
                    xtypes::TryConstructFailAction::DISCARD, false, false, false, false),
                member_type_id),
                xtypes::TypeObjectUtils::build_complete_member_detail("member",
                eprosima::fastcdr::optional<xtypes::AppliedBuiltinMemberAnnotations>(),
                eprosima::fastcdr::optional<xtypes::AppliedAnnotationSeq>())));
    xtypes::TypeIdentifierPair struct_type_ids;
    ASSERT_EQ(RETCODE_OK, xtypes::TypeObjectUtils::build_and_register_struct_type_object(
                xtypes::TypeObjectUtils::build_complete_struct_type(
                    xtypes::TypeObjectUtils::build_struct_type_flag(xtypes::ExtensibilityKind::APPENDABLE, false,
                    false),
                    xtypes::TypeObjectUtils::build_complete_struct_header(xtypes::TypeIdentifier(),
                    xtypes::TypeObjectUtils::build_complete_type_detail(
                        eprosima::fastcdr::optional<xtypes::AppliedBuiltinTypeAnnotations>(),
                        eprosima::fastcdr::optional<xtypes::AppliedAnnotationSeq>(), type_name)),
                    members), type_name, struct_type_ids));
    bool ec {false};
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().get_type_object(
                xtypes::TypeObjectUtils::retrieve_complete_type_identifier(struct_type_ids, ec), type_object));
}

// Regression test: an applied annotation whose type cannot be converted into a DynamicType must make
// create_type_w_type_object fail instead of crashing.
TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_InvalidAnnotationTypeObject)
{
    xtypes::TypeIdentifier struct_type_id;
    ASSERT_NO_FATAL_FAILURE(register_invalid_annotated_struct(struct_type_id));

    xtypes::TypeObject type_object;
    ASSERT_EQ(RETCODE_OK, DomainParticipantFactory::get_instance()->type_object_registry().get_type_object(
                struct_type_id, type_object));
    EXPECT_FALSE(DynamicTypeBuilderFactory::get_instance()->create_type_w_type_object(type_object));
}

// Regression test: a struct member whose type has an applied annotation that cannot be converted into a
// DynamicType must make create_type_w_type_object fail instead of crashing.
TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_InvalidAnnotationNestedTypeObject)
{
    xtypes::TypeIdentifier inner_type_id;
    ASSERT_NO_FATAL_FAILURE(register_invalid_annotated_struct(inner_type_id));

    xtypes::TypeObject type_object;
    ASSERT_NO_FATAL_FAILURE(register_struct_with_member("InvalidAnnotationOuterStruct", inner_type_id,
            type_object));
    EXPECT_FALSE(DynamicTypeBuilderFactory::get_instance()->create_type_w_type_object(type_object));
}

// Regression test: a struct member which is a plain sequence of a type with an applied annotation that cannot be
// converted into a DynamicType must make create_type_w_type_object fail instead of crashing.
TEST_F(DynamicTypesDDSTypesTest, DDSTypesTest_InvalidAnnotationPlainSequenceTypeObject)
{
    xtypes::TypeIdentifier inner_type_id;
    ASSERT_NO_FATAL_FAILURE(register_invalid_annotated_struct(inner_type_id));

    xtypes::TypeIdentifier sequence_type_id;
    sequence_type_id.seq_sdefn(xtypes::TypeObjectUtils::build_plain_sequence_s_elem_defn(
                xtypes::TypeObjectUtils::build_plain_collection_header(xtypes::EK_COMPLETE,
                xtypes::TypeObjectUtils::build_collection_element_flag(
                    xtypes::TryConstructFailAction::DISCARD, false)),
                10, eprosima::fastcdr::external<xtypes::TypeIdentifier>(
                    new xtypes::TypeIdentifier(inner_type_id))));

    xtypes::TypeObject type_object;
    ASSERT_NO_FATAL_FAILURE(register_struct_with_member("InvalidAnnotationSequenceStruct", sequence_type_id,
            type_object));
    EXPECT_FALSE(DynamicTypeBuilderFactory::get_instance()->create_type_w_type_object(type_object));
}

} // dds
} // fastdds
} // eprosima
