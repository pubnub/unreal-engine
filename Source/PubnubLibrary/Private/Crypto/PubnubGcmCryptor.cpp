// Copyright 2026 PubNub Inc. All Rights Reserved.

#include "Crypto/PubnubGcmCryptor.h"
#include "Crypto/PubnubNativeCryptor.h"
#include "PubnubSubsystem.h"
#include "PubNub.h"

// Decrypt-only AES-256-GCM cryptor. The public C header does not declare it.
// pubnub_crypto_module_aes_cbc and pubnub_crypto_module_legacy create one internally.
// A module from pubnub_crypto_module_create does not, so this plugin registers one.
extern "C" pubnub_crypto_provider_t* pn_cryptor_aes_gcm_create(const char* cipher_key, pubnub_allocator_provider_t* alloc);

void UPubnubGcmCryptor::SetCipherKey(const FString& NewCipherKey)
{
	if (bSealed)
	{
		UE_LOG(PubnubLog, Warning, TEXT("AES-GCM cryptor cipher key is sealed by a crypto module and was not changed."));
		return;
	}

	if (CipherKey == NewCipherKey)
	{
		return;
	}

	DestroyNativeCryptor();
	CipherKey = NewCipherKey;
}

void UPubnubGcmCryptor::BeginDestroy()
{
	DestroyNativeCryptor();
	Super::BeginDestroy();
}

pubnub_crypto_provider_t* UPubnubGcmCryptor::GetNativeCryptor()
{
	if (NativeCryptor)
	{
		return NativeCryptor;
	}
	if (CipherKey.IsEmpty())
	{
		UE_LOG(PubnubLog, Error, TEXT("AES-GCM cryptor cipher key is empty. Call SetCipherKey first."));
		return nullptr;
	}

	const FTCHARToUTF8 KeyUtf8(*CipherKey);
	NativeCryptor = pn_cryptor_aes_gcm_create(KeyUtf8.Get(), nullptr);
	if (!NativeCryptor)
	{
		UE_LOG(PubnubLog, Error, TEXT("pn_cryptor_aes_gcm_create failed."));
	}
	return NativeCryptor;
}

void UPubnubGcmCryptor::Seal()
{
	bSealed = true;
}

TArray<uint8> UPubnubGcmCryptor::GetIdentifier_Implementation()
{
	if (pubnub_crypto_provider_t* Cryptor = GetNativeCryptor())
	{
		return PubnubNativeCryptor::CopyIdentifier(Cryptor);
	}
	return TArray<uint8>();
}

FPubnubEncryptedData UPubnubGcmCryptor::Encrypt_Implementation(const FString& /*Data*/)
{
	UE_LOG(PubnubLog, Warning, TEXT("AES-GCM cryptor cannot encrypt. It only decrypts ACGM payloads."));
	return FPubnubEncryptedData();
}

FString UPubnubGcmCryptor::Decrypt_Implementation(const FPubnubEncryptedData& Data)
{
	FString Plain;
	pubnub_crypto_provider_t* Cryptor = GetNativeCryptor();
	if (!Cryptor || !PubnubNativeCryptor::DecryptUtf8(Cryptor, Data, Plain))
	{
		return FString();
	}
	return Plain;
}

void UPubnubGcmCryptor::DestroyNativeCryptor()
{
	if (NativeCryptor)
	{
		pubnub_cryptor_destroy(NativeCryptor);
		NativeCryptor = nullptr;
	}
}
