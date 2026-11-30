// Copyright 2026 PubNub Inc. All Rights Reserved.

#include "Crypto/PubnubCryptoModule.h"
#include "Crypto/PubnubAesCryptor.h"
#include "Crypto/PubnubGcmCryptor.h"
#include "Crypto/PubnubLegacyCryptor.h"
#include "FunctionLibraries/PubnubInternalUtilities.h"
#include "PubnubSubsystem.h"
#include "PubNub.h"
#include "UObject/Package.h"

namespace
{
	constexpr int32 MaxAdditionalCryptors = PUBNUB_CFG_CRYPTO_MAX_FALLBACK_CRYPTORS;

	pubnub_crypto_provider_t* MaterializeBuiltin(UObject* CryptorObject)
	{
		if (!CryptorObject)
		{
			return nullptr;
		}
		if (UPubnubAesCryptor* Aes = Cast<UPubnubAesCryptor>(CryptorObject))
		{
			return Aes->GetNativeCryptor();
		}
		if (UPubnubLegacyCryptor* Legacy = Cast<UPubnubLegacyCryptor>(CryptorObject))
		{
			return Legacy->GetNativeCryptor();
		}
		if (UPubnubGcmCryptor* Gcm = Cast<UPubnubGcmCryptor>(CryptorObject))
		{
			return Gcm->GetNativeCryptor();
		}

		UE_LOG(PubnubLog, Error, TEXT("Crypto module accepts only UPubnubAesCryptor, UPubnubLegacyCryptor, and UPubnubGcmCryptor."));
		return nullptr;
	}

	FString CipherKeyOf(UObject* CryptorObject)
	{
		if (UPubnubAesCryptor* Aes = Cast<UPubnubAesCryptor>(CryptorObject))
		{
			return Aes->GetCipherKey();
		}
		if (UPubnubLegacyCryptor* Legacy = Cast<UPubnubLegacyCryptor>(CryptorObject))
		{
			return Legacy->GetCipherKey();
		}
		if (UPubnubGcmCryptor* Gcm = Cast<UPubnubGcmCryptor>(CryptorObject))
		{
			return Gcm->GetCipherKey();
		}
		return FString();
	}

	void SealCryptor(UObject* CryptorObject)
	{
		if (UPubnubAesCryptor* Aes = Cast<UPubnubAesCryptor>(CryptorObject))
		{
			Aes->Seal();
		}
		else if (UPubnubLegacyCryptor* Legacy = Cast<UPubnubLegacyCryptor>(CryptorObject))
		{
			Legacy->Seal();
		}
		else if (UPubnubGcmCryptor* Gcm = Cast<UPubnubGcmCryptor>(CryptorObject))
		{
			Gcm->Seal();
		}
	}
}

bool UPubnubCryptoModule::InitCryptoModule(const TScriptInterface<IPubnubCryptorInterface>& InDefaultCryptor, const TArray<TScriptInterface<IPubnubCryptorInterface>>& InAdditionalCryptors)
{
	if (ClientBorrowCount > 0)
	{
		UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule refused. A live client still uses this crypto module."));
		return false;
	}

	if (Cast<UPubnubGcmCryptor>(InDefaultCryptor.GetObject()))
	{
		UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule failed. UPubnubGcmCryptor cannot be the default cryptor because AES-GCM encryption is not available."));
		return false;
	}

	bool bCallerGcm = false;
	int32 AdditionalCount = 0;
	for (const TScriptInterface<IPubnubCryptorInterface>& Candidate : InAdditionalCryptors)
	{
		UObject* CryptorObject = Candidate.GetObject();
		if (!CryptorObject)
		{
			continue;
		}
		++AdditionalCount;
		if (Cast<UPubnubGcmCryptor>(CryptorObject))
		{
			if (bCallerGcm)
			{
				UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule accepts one AES-GCM cryptor. Decryption matches the 4-byte id ACGM."));
				return false;
			}
			bCallerGcm = true;
		}
	}

	// The C module matches a cryptor by its 4-byte id and stops at the first hit, so a second
	// ACGM cryptor would never run. Reserve one fallback slot when the caller did not pass one.
	const bool bAddGcm = !bCallerGcm;
	const int32 AdditionalLimit = bAddGcm ? MaxAdditionalCryptors - 1 : MaxAdditionalCryptors;
	if (AdditionalCount > AdditionalLimit)
	{
		UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule accepts at most %d additional cryptors, including the AES-GCM decryptor."), MaxAdditionalCryptors);
		return false;
	}

	pubnub_crypto_provider_t* DefaultNative = MaterializeBuiltin(InDefaultCryptor.GetObject());
	if (!DefaultNative)
	{
		UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule failed. Default cryptor is missing or is not a built-in AES/Legacy cryptor with a cipher key."));
		return false;
	}

	pubnub_crypto_provider_t* Others[MaxAdditionalCryptors] = {};
	int32 OthersCount = 0;
	for (const TScriptInterface<IPubnubCryptorInterface>& Candidate : InAdditionalCryptors)
	{
		if (!Candidate.GetObject())
		{
			UE_LOG(PubnubLog, Warning, TEXT("InitCryptoModule skipped an empty additional cryptor."));
			continue;
		}

		pubnub_crypto_provider_t* Native = MaterializeBuiltin(Candidate.GetObject());
		if (!Native)
		{
			UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule failed on an additional cryptor."));
			return false;
		}
		Others[OthersCount++] = Native;
	}

	UPubnubGcmCryptor* AutoGcm = nullptr;
	if (bAddGcm)
	{
		const FString DefaultKey = CipherKeyOf(InDefaultCryptor.GetObject());
		AutoGcm = UPubnubInternalUtilities::SafeNewObject<UPubnubGcmCryptor>(GetTransientPackage());
		if (!AutoGcm)
		{
			UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule failed to create the AES-GCM decryptor."));
			return false;
		}
		AutoGcm->SetCipherKey(DefaultKey);
		pubnub_crypto_provider_t* GcmNative = AutoGcm->GetNativeCryptor();
		if (!GcmNative)
		{
			return false;
		}
		if (OthersCount >= MaxAdditionalCryptors)
		{
			UE_LOG(PubnubLog, Error, TEXT("InitCryptoModule has no free slot for the AES-GCM decryptor."));
			return false;
		}
		Others[OthersCount++] = GcmNative;
	}

	pubnub_crypto_provider_t** OthersArg = OthersCount > 0 ? Others : nullptr;
	pubnub_crypto_module_t* NewModule = pubnub_crypto_module_create(DefaultNative, OthersArg, static_cast<size_t>(OthersCount), nullptr);
	if (!NewModule)
	{
		UE_LOG(PubnubLog, Error, TEXT("pubnub_crypto_module_create failed."));
		return false;
	}

	if (CCoreModule)
	{
		UE_LOG(PubnubLog, Warning, TEXT("InitCryptoModule replaced an existing crypto module. Create the client after this call."));
	}
	DestroyCCoreModule();
	CCoreModule = NewModule;

	SealCryptor(InDefaultCryptor.GetObject());
	DefaultCryptor = InDefaultCryptor;
	AdditionalCryptors.Reset();
	for (const TScriptInterface<IPubnubCryptorInterface>& Candidate : InAdditionalCryptors)
	{
		if (Candidate.GetObject())
		{
			SealCryptor(Candidate.GetObject());
			AdditionalCryptors.Add(Candidate);
		}
	}
	if (AutoGcm)
	{
		SealCryptor(AutoGcm);
		TScriptInterface<IPubnubCryptorInterface> AutoGcmInterface;
		AutoGcmInterface.SetObject(AutoGcm);
		AutoGcmInterface.SetInterface(Cast<IPubnubCryptorInterface>(AutoGcm));
		AdditionalCryptors.Add(AutoGcmInterface);
	}
	return true;
}

bool UPubnubCryptoModule::InitAesCbcCryptoModule(const FString& CipherKey, bool bUseRandomIV)
{
	if (ClientBorrowCount > 0)
	{
		UE_LOG(PubnubLog, Error, TEXT("InitAesCbcCryptoModule refused. A live client still uses this crypto module."));
		return false;
	}
	if (CipherKey.IsEmpty())
	{
		UE_LOG(PubnubLog, Error, TEXT("InitAesCbcCryptoModule failed. Cipher key is empty."));
		return false;
	}

	const FTCHARToUTF8 KeyUtf8(*CipherKey);
	pubnub_crypto_module_t* NewModule = pubnub_crypto_module_aes_cbc(KeyUtf8.Get(), bUseRandomIV ? 1 : 0, nullptr);
	return InstallFactoryModule(NewModule, TEXT("AES-CBC crypto module creation failed."));
}

bool UPubnubCryptoModule::InitLegacyCryptoModule(const FString& CipherKey, bool bUseRandomIV)
{
	if (ClientBorrowCount > 0)
	{
		UE_LOG(PubnubLog, Error, TEXT("InitLegacyCryptoModule refused. A live client still uses this crypto module."));
		return false;
	}
	if (CipherKey.IsEmpty())
	{
		UE_LOG(PubnubLog, Error, TEXT("InitLegacyCryptoModule failed. Cipher key is empty."));
		return false;
	}

	const FTCHARToUTF8 KeyUtf8(*CipherKey);
	pubnub_crypto_module_t* NewModule = pubnub_crypto_module_legacy(KeyUtf8.Get(), bUseRandomIV ? 1 : 0, nullptr);
	return InstallFactoryModule(NewModule, TEXT("Legacy crypto module creation failed."));
}

bool UPubnubCryptoModule::InstallFactoryModule(pubnub_crypto_module_t* NewModule, const TCHAR* FailureText)
{
	if (!NewModule)
	{
		UE_LOG(PubnubLog, Error, TEXT("%s"), FailureText);
		return false;
	}

	if (CCoreModule)
	{
		UE_LOG(PubnubLog, Warning, TEXT("Crypto module replaced an existing module. Create the client after this call."));
	}
	DestroyCCoreModule();
	CCoreModule = NewModule;
	DefaultCryptor.SetObject(nullptr);
	DefaultCryptor.SetInterface(nullptr);
	AdditionalCryptors.Reset();
	return true;
}

void UPubnubCryptoModule::BeginDestroy()
{
	// pubnub_create borrows this pointer for the life of the context. Client BeginDestroy
	// can run after this one, so leave the module until that client releases it.
	if (ClientBorrowCount == 0)
	{
		DestroyCCoreModule();
	}
	Super::BeginDestroy();
}

void UPubnubCryptoModule::AddClientBorrow()
{
	++ClientBorrowCount;
}

void UPubnubCryptoModule::RemoveClientBorrow()
{
	if (ClientBorrowCount > 0)
	{
		--ClientBorrowCount;
	}
	if (ClientBorrowCount == 0 && HasAnyFlags(RF_BeginDestroyed))
	{
		DestroyCCoreModule();
	}
}

void UPubnubCryptoModule::DestroyCCoreModule()
{
	if (CCoreModule)
	{
		pubnub_crypto_module_destroy(CCoreModule);
		CCoreModule = nullptr;
	}
}
