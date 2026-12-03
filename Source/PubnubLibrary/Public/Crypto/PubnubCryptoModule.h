// Copyright 2026 PubNub Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Crypto/PubnubCryptorInterface.h"
#include "PubnubCryptoModule.generated.h"

struct pubnub_crypto_module;

class UPubnubClient;

/**
 * Holds the cryptors used for payload encryption.
 *
 * Assign an initialized module to FPubnubConfig::CryptoModule before UPubnubSubsystem::CreatePubnubClient.
 * The client keeps that module for publish, subscribe, history, and files.
 * Init refuses to replace it while any client still holds it.
 *
 * The default cryptor encrypts outbound payloads. Additional cryptors are used only when decrypting
 * a payload whose 4-byte id matches them. At most 4 additional cryptors are accepted, including
 * the AES-GCM cryptor described below.
 *
 * InitAesCbcCryptoModule and InitLegacyCryptoModule build the standard set for one cipher key:
 * AES-CBC, legacy, and AES-256-GCM. The named method chooses which cryptor encrypts.
 * The other two are used only when decrypting.
 *
 * InitCryptoModule registers the cryptors you pass. UPubnubAesCryptor and UPubnubLegacyCryptor can be the default.
 * UPubnubGcmCryptor decrypts AES-256-GCM (identifier "ACGM") and cannot encrypt, so it cannot be the default.
 * When that list has no GCM cryptor, InitCryptoModule registers one that uses the default cryptor's cipher key.
 * A GCM cryptor passed by the caller is used instead of that automatic one. Only one GCM cryptor is accepted.
 * Custom cryptors are rejected.
 */
UCLASS(Blueprintable)
class PUBNUBLIBRARY_API UPubnubCryptoModule : public UObject
{
	GENERATED_BODY()

	friend class UPubnubClient;

public:
	/**
	 * Registers cryptors and prepares this module for client creation.
	 * Each cryptor must already have its cipher key set.
	 * The default cryptor must be UPubnubAesCryptor or UPubnubLegacyCryptor.
	 * Fails when a live client still holds this module.
	 * @return true when the module is ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "PubNub|Crypto")
	bool InitCryptoModule(const TScriptInterface<IPubnubCryptorInterface>& InDefaultCryptor, const TArray<TScriptInterface<IPubnubCryptorInterface>>& InAdditionalCryptors);

	/**
	 * Prepares this module to encrypt with AES-256-CBC (identifier "ACRH").
	 * Decrypts AES-CBC, legacy, and AES-256-GCM payloads written with CipherKey.
	 * bUseRandomIV selects the legacy decryptor. True expects a random IV prepended to legacy ciphertext.
	 * False uses the static IV "0123456789012345". AES-CBC encryption always uses a random IV.
	 * Fails when a live client still holds this module, or when CipherKey is empty.
	 * @return true when the module is ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "PubNub|Crypto")
	bool InitAesCbcCryptoModule(const FString& CipherKey, bool bUseRandomIV = true);

	/**
	 * Prepares this module to encrypt with the legacy cryptor (identifier {0,0,0,0}).
	 * Decrypts legacy, AES-CBC, and AES-256-GCM payloads written with CipherKey.
	 * bUseRandomIV true prepends a random IV to each legacy ciphertext. False uses the static IV "0123456789012345".
	 * Fails when a live client still holds this module, or when CipherKey is empty.
	 * @return true when the module is ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "PubNub|Crypto")
	bool InitLegacyCryptoModule(const FString& CipherKey, bool bUseRandomIV = true);

	virtual void BeginDestroy() override;

	/** Null until InitCryptoModule, InitAesCbcCryptoModule, or InitLegacyCryptoModule succeeds. */
	pubnub_crypto_module* GetCCoreModule() const { return CCoreModule; }

private:
	void AddClientBorrow();
	void RemoveClientBorrow();
	void DestroyCCoreModule();
	bool InstallFactoryModule(pubnub_crypto_module* NewModule, const TCHAR* FailureText);

	UPROPERTY()
	TScriptInterface<IPubnubCryptorInterface> DefaultCryptor;

	UPROPERTY()
	TArray<TScriptInterface<IPubnubCryptorInterface>> AdditionalCryptors;

	pubnub_crypto_module* CCoreModule = nullptr;

	/** Live contexts that borrowed CCoreModule. pubnub_create does not copy it. */
	int32 ClientBorrowCount = 0;
};
