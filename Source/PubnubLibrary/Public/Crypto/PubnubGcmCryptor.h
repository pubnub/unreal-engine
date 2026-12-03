// Copyright 2026 PubNub Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Crypto/PubnubCryptorInterface.h"
#include "PubnubGcmCryptor.generated.h"

struct pubnub_crypto_provider;

/**
 * AES-256-GCM cryptor (identifier "ACGM").
 *
 * Decrypts payloads produced by AES-256-GCM. Encryption is not available: Encrypt returns empty data.
 * The cipher key is hashed with SHA-256, the same way as UPubnubAesCryptor.
 * Metadata is the 12-byte nonce. The 16-byte authentication tag is the end of the ciphertext.
 * Call SetCipherKey before Decrypt or UPubnubCryptoModule::InitCryptoModule.
 * UPubnubCryptoModule cannot use this cryptor as the default, because it cannot encrypt.
 */
UCLASS(Blueprintable)
class PUBNUBLIBRARY_API UPubnubGcmCryptor : public UObject, public IPubnubCryptorInterface
{
	GENERATED_BODY()

public:
	/** Sets the cipher key. Required before decryption or module init. */
	UFUNCTION(BlueprintCallable, Category = "PubNub|Crypto")
	void SetCipherKey(const FString& NewCipherKey);

	/** Returns the cipher key currently stored on this object. */
	UFUNCTION(BlueprintCallable, Category = "PubNub|Crypto")
	FString GetCipherKey() const { return CipherKey; }

	virtual void BeginDestroy() override;

	/** Native cryptor. Null until the key has been applied. */
	pubnub_crypto_provider* GetNativeCryptor();

	/** Stops further key changes. Called when a crypto module takes this cryptor. */
	void Seal();

protected:
	UPROPERTY()
	FString CipherKey;

private:
	virtual TArray<uint8> GetIdentifier_Implementation() override;
	virtual FPubnubEncryptedData Encrypt_Implementation(const FString& Data) override;
	virtual FString Decrypt_Implementation(const FPubnubEncryptedData& Data) override;

	void DestroyNativeCryptor();

	pubnub_crypto_provider* NativeCryptor = nullptr;
	bool bSealed = false;
};
