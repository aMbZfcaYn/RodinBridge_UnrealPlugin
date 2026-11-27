#include "RodinModelBundle.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

namespace
{
struct FFile
{
    TSharedPtr<FJsonObject> Object;
    FString Name;
    FString Format;
    FString Group;
};

bool ReadList(const TArray<TSharedPtr<FJsonValue>>& List, const FString& Group, TArray<FFile>& Files, FString& Error)
{
    for (const auto& Value : List)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        if (!Value || !Value->TryGetObject(Object) || !Object || !*Object)
        {
            Error = TEXT("Invalid Rodin file entry.");
            return false;
        }
        FString Name, Format;
        (*Object)->TryGetStringField(TEXT("filename"), Name);
        (*Object)->TryGetStringField(TEXT("format"), Format);
        const FString Extension = FPaths::GetExtension(Name).ToLower();
        Format = Format.IsEmpty() ? Extension : Format.ToLower();
        if (Format.IsEmpty() && Name.IsEmpty()) Format = TEXT("usdz"); // Original format-less USDZ reply.
        if (Format != TEXT("fbx") && Format != TEXT("usdz") && Format != TEXT("png") &&
            Format != TEXT("jpg") && Format != TEXT("jpeg") && Format != TEXT("tga")) continue;
        if (Name.IsEmpty() && Format == TEXT("usdz")) Name = TEXT("model.usdz");
        else if (Extension != Format || Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")) || Name.Contains(TEXT(":")) ||
            !FPaths::ValidatePath(Name) || Name.EndsWith(TEXT(".")) || Name.EndsWith(TEXT(" ")))
        {
            Error = TEXT("Invalid filename in Rodin transfer.");
            return false;
        }
        Files.Add({*Object, MoveTemp(Name), MoveTemp(Format), Group});
    }
    return true;
}

bool SaveFile(const FFile& File, const FString& Folder, FString& Error)
{
    FString Content;
    if (!File.Object->TryGetStringField(TEXT("content"), Content) || Content.IsEmpty())
    {
        Error = FString::Printf(TEXT("Missing content for %s."), *File.Name);
        return false;
    }
    int32 Offset = 0;
    if (Content.StartsWith(TEXT("data:"), ESearchCase::IgnoreCase))
    {
        const int32 Comma = Content.Find(TEXT(","), ESearchCase::CaseSensitive, ESearchDir::FromStart);
        if (Comma < 0 || Comma > 128 || !Content.Left(Comma).EndsWith(TEXT(";base64"), ESearchCase::IgnoreCase))
        {
            Error = FString::Printf(TEXT("Invalid Data URL for %s."), *File.Name);
            return false;
        }
        Offset = Comma + 1;
    }
    if (Offset) Content.RightChopInline(Offset, EAllowShrinking::No);
    TArray<uint8> Bytes;
    if (!FBase64::Decode(Content, Bytes) || Bytes.IsEmpty())
    {
        Error = FString::Printf(TEXT("Invalid base64 content for %s."), *File.Name);
        return false;
    }
    const FString Directory = File.Group.IsEmpty() ? Folder : Folder / File.Group;
    if (!IFileManager::Get().MakeDirectory(*Directory, true) ||
        !FFileHelper::SaveArrayToFile(Bytes, *(Directory / File.Name)))
    {
        Error = FString::Printf(TEXT("Could not save %s to the Rodin cache."), *File.Name);
        return false;
    }
    return true;
}
}

bool RodinModelBundle::Save(const FString& Message, const FString& CacheRoot, FString& ImportPath, FString& Error)
{
    ImportPath.Reset();
    Error.Reset();
    TSharedPtr<FJsonObject> Root;
    const TSharedPtr<FJsonObject>* Data = nullptr;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Message), Root) || !Root ||
        !Root->TryGetObjectField(TEXT("data"), Data) || !Data || !*Data)
    {
        Error = TEXT("Invalid Rodin model message.");
        return false;
    }

    TArray<FFile> Files;
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    const TSharedPtr<FJsonObject>* Groups = nullptr;
    if ((*Data)->TryGetArrayField(TEXT("files"), List))
    {
        if (!ReadList(*List, FString(), Files, Error)) return false;
    }
    else if ((*Data)->TryGetObjectField(TEXT("files"), Groups) && Groups && *Groups)
    {
        for (const TCHAR* Group : {TEXT("pbr"), TEXT("shaded"), TEXT("animations")})
        {
            if ((*Groups)->TryGetArrayField(Group, List) && !ReadList(*List, Group, Files, Error)) return false;
        }
    }
    Root.Reset();

    const bool bHasFbx = Files.ContainsByPredicate([](const FFile& File) { return File.Format == TEXT("fbx"); });
    const FFile* Usdz = Files.FindByPredicate([](const FFile& File) { return File.Format == TEXT("usdz"); });
    if (!bHasFbx && !Usdz)
    {
        Error = TEXT("The Rodin transfer contains no FBX or USDZ file.");
        return false;
    }

    const FString Folder = FPaths::ConvertRelativePathToFull(CacheRoot / FGuid::NewGuid().ToString(EGuidFormats::Digits));
    ON_SCOPE_EXIT
    {
        if (ImportPath.IsEmpty()) IFileManager::Get().DeleteDirectory(*Folder, false, true);
    };
    if (!bHasFbx)
    {
        if (!SaveFile(*Usdz, Folder, Error)) return false;
        ImportPath = Usdz->Group.IsEmpty() ? Folder / Usdz->Name : Folder / Usdz->Group / Usdz->Name;
        return true;
    }

    TArray<TSharedPtr<FJsonValue>> Entries;
    TSet<FString> Paths;
    for (const FFile& File : Files)
    {
        if (File.Format == TEXT("usdz")) continue;
        const FString Relative = File.Group.IsEmpty() ? File.Name : File.Group / File.Name;
        if (Paths.Contains(Relative.ToLower()))
        {
            Error = FString::Printf(TEXT("Duplicate filename in Rodin transfer: %s."), *Relative);
            return false;
        }
        Paths.Add(Relative.ToLower());
        if (!SaveFile(File, Folder, Error)) return false;
        auto Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("path"), Relative);
        Entry->SetStringField(TEXT("format"), File.Format);
        Entry->SetStringField(TEXT("group"), File.Group);
        FString Role;
        if (File.Object->TryGetStringField(TEXT("role"), Role)) Entry->SetStringField(TEXT("role"), Role);
        Entries.Add(MakeShared<FJsonValueObject>(Entry));
    }
    FString Manifest;
    const FString ManifestPath = Folder / TEXT("transfer.rodinbundle");
    if (!FJsonSerializer::Serialize(Entries, TJsonWriterFactory<>::Create(&Manifest)) ||
        !FFileHelper::SaveStringToFile(Manifest, *ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("Could not write the Rodin transfer manifest.");
        return false;
    }
    ImportPath = ManifestPath;
    UE_LOG(LogTemp, Log, TEXT("Rodin cached %d FBX transfer files in %s"), Entries.Num(), *Folder);
    return true;
}
