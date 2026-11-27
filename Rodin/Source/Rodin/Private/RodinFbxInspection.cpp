#include "RodinImport.h"

THIRD_PARTY_INCLUDES_START
#include <fbxsdk.h>
THIRD_PARTY_INCLUDES_END

namespace
{
bool HasTransformKeys(FbxNode* Node, FbxAnimLayer* Layer)
{
    for (auto* Property : {&Node->LclTranslation, &Node->LclRotation, &Node->LclScaling})
        for (const char* Channel : {FBXSDK_CURVENODE_COMPONENT_X, FBXSDK_CURVENODE_COMPONENT_Y, FBXSDK_CURVENODE_COMPONENT_Z})
            if (const FbxAnimCurve* Curve = Property->GetCurve(Layer, Channel); Curve && Curve->KeyGetCount() > 1)
                return true;
    for (int32 Index = 0; Index < Node->GetChildCount(); ++Index)
        if (HasTransformKeys(Node->GetChild(Index), Layer)) return true;
    return false;
}

// UE folds Blender's top-level Armature null into the mesh reference pose but
// can still sample the animation root relative to that null. Record only a
// constant, positive, uniform scale so authored scaling curves remain intact.
void FindScaledArmature(FbxScene* Scene, FName& WrappedRoot, double& WrapperScale)
{
    FbxNode* Armature = Scene->GetRootNode()->FindChild("Armature", false);
    if (!Armature || !Armature->GetNodeAttribute() ||
        Armature->GetNodeAttribute()->GetAttributeType() != FbxNodeAttribute::eNull) return;
    FbxNode* RootBone = nullptr;
    for (int32 Index = 0; Index < Armature->GetChildCount(); ++Index)
    {
        FbxNode* Child = Armature->GetChild(Index);
        if (!Child->GetSkeleton()) continue;
        if (RootBone) return;
        RootBone = Child;
    }
    if (!RootBone) return;

    const FbxDouble3 Scale = Armature->LclScaling.Get();
    const double Factor = Scale[0];
    if (!FMath::IsFinite(Factor) || Factor <= UE_SMALL_NUMBER || FMath::IsNearlyEqual(Factor, 1.0) ||
        !FMath::IsNearlyEqual(Scale[1], Factor) || !FMath::IsNearlyEqual(Scale[2], Factor)) return;
    for (int32 StackIndex = 0; StackIndex < Scene->GetSrcObjectCount<FbxAnimStack>(); ++StackIndex)
    {
        FbxAnimStack* Stack = Scene->GetSrcObject<FbxAnimStack>(StackIndex);
        for (int32 LayerIndex = 0; LayerIndex < Stack->GetMemberCount<FbxAnimLayer>(); ++LayerIndex)
        {
            FbxAnimLayer* Layer = Stack->GetMember<FbxAnimLayer>(LayerIndex);
            for (const char* Channel : {FBXSDK_CURVENODE_COMPONENT_X, FBXSDK_CURVENODE_COMPONENT_Y, FBXSDK_CURVENODE_COMPONENT_Z})
                if (const FbxAnimCurve* Curve = Armature->LclScaling.GetCurve(Layer, Channel))
                    for (int32 Key = 0; Key < Curve->KeyGetCount(); ++Key)
                        if (!FMath::IsNearlyEqual(double(Curve->KeyGetValue(Key)), Factor, Factor * 0.0001)) return;
        }
    }
    WrappedRoot = FName(UTF8_TO_TCHAR(RootBone->GetName()));
    WrapperScale = Factor;
}
}

bool URodinImport::InspectFbx(const FString& Filename, bool& bHasMesh, bool& bHasSkin, TArray<FString>& Takes,
    FName& WrappedRoot, double& WrapperScale)
{
    bHasMesh = false;
    bHasSkin = false;
    Takes.Reset();
    WrappedRoot = NAME_None;
    WrapperScale = 1.0;
    auto DestroyManager = [](FbxManager* Manager) { if (Manager) Manager->Destroy(); };
    TUniquePtr<FbxManager, decltype(DestroyManager)> Manager(FbxManager::Create(), DestroyManager);
    if (!Manager) return false;

    FbxIOSettings* Settings = FbxIOSettings::Create(Manager.Get(), IOSROOT);
    Manager->SetIOSettings(Settings);
    Settings->SetBoolProp(IMP_FBX_MATERIAL, false);
    Settings->SetBoolProp(IMP_FBX_TEXTURE, false);
    Settings->SetBoolProp(IMP_FBX_EXTRACT_EMBEDDED_DATA, false);
    FbxImporter* Importer = FbxImporter::Create(Manager.Get(), "");
    if (!Importer->Initialize(TCHAR_TO_UTF8(*Filename), -1, Settings) || !Importer->IsFBX()) return false;
    FbxScene* Scene = FbxScene::Create(Manager.Get(), "");
    if (!Importer->Import(Scene)) return false;
    const FbxIOFileHeaderInfo* Header = Importer->GetFileHeaderInfo();
    if (Header && FString(UTF8_TO_TCHAR(Header->mCreator.Buffer())).StartsWith(TEXT("Blender")))
        FindScaledArmature(Scene, WrappedRoot, WrapperScale);

    const int32 MeshCount = Scene->GetSrcObjectCount<FbxMesh>();
    bHasMesh = MeshCount > 0;
    for (int32 Index = 0; Index < MeshCount; ++Index)
        if (Scene->GetSrcObject<FbxMesh>(Index)->GetDeformerCount(FbxDeformer::eSkin) > 0)
        {
            bHasSkin = true;
            break;
        }
    for (int32 Index = 0; Index < Scene->GetSrcObjectCount<FbxAnimStack>(); ++Index)
    {
        FbxAnimStack* Stack = Scene->GetSrcObject<FbxAnimStack>(Index);
        for (int32 LayerIndex = 0; LayerIndex < Stack->GetMemberCount<FbxAnimLayer>(); ++LayerIndex)
            if (HasTransformKeys(Scene->GetRootNode(), Stack->GetMember<FbxAnimLayer>(LayerIndex)))
            {
                Takes.Add(UTF8_TO_TCHAR(Stack->GetName()));
                break;
            }
    }
    return true;
}
