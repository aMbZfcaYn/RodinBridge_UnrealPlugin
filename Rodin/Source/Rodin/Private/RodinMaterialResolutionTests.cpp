#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RodinMaterialResolutionPanel.h"
#include "RodinWSServer.h"
#include "Blueprint/UserWidget.h"
#include "Components/ComboBoxString.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "EditorUtilityWidget.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_VariableGet.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
    constexpr auto ResolutionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    const TCHAR* PanelPaths[] = {TEXT("/Rodin/TaskPanel.TaskPanel"), TEXT("/Rodin/TaskPanel_wide.TaskPanel_wide")};

    FString ReadCachedResolution(UUserWidget* Widget)
    {
        FStrProperty* Property = FindFProperty<FStrProperty>(Widget->GetClass(), TEXT("Resolution Mat"));
        return Property ? Property->GetPropertyValue_InContainer(Widget) : FString();
    }

    UComboBoxString* ResolutionCombo(UUserWidget* Widget)
    {
        FObjectProperty* Property = FindFProperty<FObjectProperty>(Widget->GetClass(), TEXT("ComboBoxString"));
        return Property ? Cast<UComboBoxString>(Property->GetObjectPropertyValue_InContainer(Widget)) : nullptr;
    }

    void BuildSubmission(URodinWSServer* Server, bool bMulti, bool bPBR, const FString& Resolution,
        bool& Ready, FString& Json)
    {
        bool Loaded = false;
        FString Id;
        if (bMulti)
            Server->ST_SubmitInfo_Multi(TEXT("Image"), TEXT("resolution audit"), TEXT("OneClick"), !bPBR, bPBR, true, true,
                Resolution, TEXT("Center"), {}, TEXT("Quad"), TEXT(""), TEXT("Rough"), TEXT("Default"),
                1.0f, 1.0f, 0.1f, 18000, Loaded, Ready, Json, Id, {});
        else
            Server->ST_SubmitInfo(TEXT("Image"), TEXT("resolution audit"), TEXT("OneClick"), !bPBR, bPBR, true, true,
                Resolution, TEXT("Center"), TEXT(""), TEXT("Quad"), TEXT(""), TEXT("Rough"), TEXT("Default"),
                1.0f, 1.0f, 0.1f, 18000, Loaded, Ready, Json, Id, {});
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinResolutionLayoutTest, "Rodin.MaterialResolution.PanelGraphAndIdempotence", ResolutionTestFlags)
bool FRodinResolutionLayoutTest::RunTest(const FString& Parameters)
{
    for (const TCHAR* Path : PanelPaths)
    {
        UBlueprint* Panel = LoadObject<UBlueprint>(nullptr, Path);
        if (!TestNotNull(TEXT("Panel"), Panel)) return false;
        const bool bWasDirty = Panel->GetOutermost()->IsDirty();
        FString Error;
        if (!TestTrue(TEXT("Adapt panel"), RodinMaterialResolutionPanel::Apply(Panel, Error)))
        {
            AddError(Error);
            return false;
        }
        int32 BeforeNodes = 0, AfterNodes = 0, DirectReads = 0, BoundEvents = 0, Initializations = 0;
        TArray<UEdGraph*> Graphs = Panel->UbergraphPages;
        Graphs.Append(Panel->FunctionGraphs);
        for (UEdGraph* Graph : Graphs)
        {
            BeforeNodes += Graph->Nodes.Num();
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (Node->NodeComment == TEXT("Rodin.MaterialResolution.ReadSelection"))
                {
                    ++DirectReads;
                    UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
                    TestTrue(TEXT("Submit/Export/initialization read the selected option"),
                        Call && Call->GetFunctionName() == TEXT("GetSelectedOption"));
                }
                if (UK2Node_ComponentBoundEvent* Event = Cast<UK2Node_ComponentBoundEvent>(Node))
                    if (Event->ComponentPropertyName == TEXT("ComboBoxString") && Event->DelegatePropertyName == TEXT("OnSelectionChanged")) ++BoundEvents;
                if (Node->NodeComment == TEXT("Rodin.MaterialResolution.InitialSelection")) ++Initializations;
                if (UK2Node_VariableGet* Get = Cast<UK2Node_VariableGet>(Node))
                    if (Get->VariableReference.GetMemberName() == TEXT("Resolution Mat"))
                        TestTrue(TEXT("No Submit/Export consumer still reads the stale cache"), Get->FindPinChecked(TEXT("Resolution Mat"))->LinkedTo.IsEmpty());
            }
        }
        TestEqual(TEXT("Three Submit/Export reads plus initial read"), DirectReads, 4);
        TestEqual(TEXT("Exactly one selection handler"), BoundEvents, 1);
        TestEqual(TEXT("Exactly one initial synchronization"), Initializations, 1);
        TestTrue(TEXT("Applying again succeeds"), RodinMaterialResolutionPanel::Apply(Panel, Error));
        for (UEdGraph* Graph : Graphs) AfterNodes += Graph->Nodes.Num();
        TestEqual(TEXT("No duplicate nodes on reopening"), AfterNodes, BeforeNodes);
        TestEqual(TEXT("Source package dirty state preserved"), Panel->GetOutermost()->IsDirty(), bWasDirty);
    }
    UBlueprint* Unsupported = NewObject<UBlueprint>();
    FString Error;
    TestFalse(TEXT("Unsupported panel fails without mutation"), RodinMaterialResolutionPanel::Apply(Unsupported, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinResolutionSelectionTest, "Rodin.MaterialResolution.SelectionAndSubmittedJson", ResolutionTestFlags)
bool FRodinResolutionSelectionTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("Editor"), GEditor)) return false;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!TestNotNull(TEXT("Editor world"), World)) return false;
    URodinWSServer* Server = NewObject<URodinWSServer>();
    for (const TCHAR* Path : PanelPaths)
    {
        UBlueprint* Panel = LoadObject<UBlueprint>(nullptr, Path);
        FString Error;
        if (!TestTrue(TEXT("Adapt panel"), RodinMaterialResolutionPanel::Apply(Panel, Error))) return false;
        UEditorUtilityWidget* Widget = CreateWidget<UEditorUtilityWidget>(World, TSubclassOf<UUserWidget>(Panel->GeneratedClass.Get()));
        if (!TestNotNull(TEXT("Widget"), Widget)) return false;
        Widget->TakeWidget(); // Executes Construct, matching an actual newly opened tab.
        UComboBoxString* Combo = ResolutionCombo(Widget);
        if (!TestNotNull(TEXT("Resolution dropdown"), Combo)) return false;
        TestFalse(TEXT("Initial selection is not empty"), Combo->GetSelectedOption().IsEmpty());
        TestEqual(TEXT("Initial cache matches visible default, not the old 2K CDO"), ReadCachedResolution(Widget), Combo->GetSelectedOption());
        for (const TCHAR* Option : {TEXT("1K"), TEXT("2K"), TEXT("4K")})
            if (Combo->FindOptionIndex(Option) == INDEX_NONE) Combo->AddOption(Option);
        for (const TCHAR* Option : {TEXT("1K"), TEXT("2K"), TEXT("4K")})
        {
            Combo->SetSelectedOption(Option);
            TestEqual(TEXT("Selection writes back the cached property"), ReadCachedResolution(Widget), FString(Option));
            for (bool bPBR : {false, true})
            {
                for (bool bMulti : {false, true})
                {
                    bool Ready = false;
                    FString Json;
                    BuildSubmission(Server, bMulti, bPBR, Combo->GetSelectedOption(), Ready, Json);
                    TestTrue(TEXT("Submission is ready without any network send"), Ready);
                    TSharedPtr<FJsonObject> Root;
                    if (!TestTrue(TEXT("Parse constructed JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root))) return false;
                    const TSharedPtr<FJsonObject> Material = Root->GetObjectField(TEXT("task"))->GetObjectField(TEXT("config"))->GetObjectField(TEXT("material"));
                    TestEqual(TEXT("Single/multiple image JSON matches selected resolution"), Material->GetStringField(TEXT("resolution")), FString(Option));
                    TestEqual(TEXT("Material mode preserved"), Material->GetArrayField(TEXT("type"))[0]->AsString(), bPBR ? FString(TEXT("PBR")) : FString(TEXT("Shaded")));
                }
            }
        }
        // Material switches rebuild option lists. Programmatic selections must trigger the same synchronization.
        Combo->ClearOptions();
        Combo->AddOption(TEXT("1K"));
        Combo->SetSelectedOption(TEXT("1K"));
        TestEqual(TEXT("Restricted material options resynchronize"), ReadCachedResolution(Widget), FString(TEXT("1K")));
        Combo->ClearSelection();
        bool Ready = true;
        FString Json = TEXT("stale");
        BuildSubmission(Server, true, false, Combo->GetSelectedOption(), Ready, Json);
        TestFalse(TEXT("No selection cannot send a stale resolution"), Ready);
        TestTrue(TEXT("Invalid selection clears the JSON"), Json.IsEmpty());
        Combo->AddOption(TEXT("2K"));
        Combo->SetSelectedOption(TEXT("2K"));
        TestEqual(TEXT("Selection recovers after rebuilding options"), ReadCachedResolution(Widget), FString(TEXT("2K")));
        Widget->RemoveFromParent();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinResolutionValidationTest, "Rodin.MaterialResolution.InvalidSelectionRejected", ResolutionTestFlags)
bool FRodinResolutionValidationTest::RunTest(const FString& Parameters)
{
    URodinWSServer* Server = NewObject<URodinWSServer>();
    for (const TCHAR* Invalid : {TEXT(""), TEXT("512"), TEXT("8K")})
    {
        for (bool bMulti : {false, true})
        {
            bool Ready = true;
            FString Json = TEXT("old json");
            BuildSubmission(Server, bMulti, true, Invalid, Ready, Json);
            TestFalse(TEXT("Invalid resolution rejected"), Ready);
            TestTrue(TEXT("No stale output"), Json.IsEmpty());
            TestFalse(TEXT("Actionable error provided"), Server->LastSubmissionError.IsEmpty());
        }
    }
    return true;
}
#endif
