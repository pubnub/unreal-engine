// Copyright 2026 PubNub Inc. All Rights Reserved.

#include "Crypto/PubnubAesCryptor.h"
#include "Crypto/PubnubCryptoModule.h"
#include "Crypto/PubnubGcmCryptor.h"
#include "Crypto/PubnubLegacyCryptor.h"
#include "FunctionLibraries/PubnubCryptoUtilities.h"
#include "PubNub.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace
{
	// UTF-8 for "ключ 🔑 key". The trailing 0 lets this be passed as a C string.
	const uint8 GcmUnicodeKey[] = {
		0xD0, 0xBA, 0xD0, 0xBB, 0xD1, 0x8E, 0xD1, 0x87, 0x20,
		0xF0, 0x9F, 0x94, 0x91, 0x20, 0x6B, 0x65, 0x79, 0x00
	};

	struct FGcmVector
	{
		const char* KeyUtf8;
		const uint8* KeyBytes;
		const char* PayloadHex;
		const char* PlainHex;
	};

	const FGcmVector GcmVectors[] = {
		{"enigma", nullptr,
			"504e4544014143474d0c0102030405060708090a0b0cea1b5780788b593294f898dabd1d02d7219c77218ad262c4a9aecc",
			"48656c6c6f20776f726c64"},
		{"enigma", nullptr,
			"504e4544014143474d0c111111111111111111111111d138fbfc4bd0c337e29d9f2c98a5dd072360f4433e2979f440fc7827b3",
			"68c3a96c6c6f20e4bda0e5a5bd"},
		{"myCipherKey", nullptr,
			"504e4544014143474d0c000102030405060708090a0bc411f0f18fefca7becf7235b4d09b970d4d56d19",
			"00ff7f80"},
		{"enigma", nullptr,
			"504e4544014143474d0cffffffffffffffffffffffff0d54b73ce2509d4e7655043f5b103cb4f1e78738a73a2f56109813955359b4784774de1954f835d4d739805631c5cdcc3467607259",
			"7b2274657874223a2248656c6c6f2c20e4b896e7958c2120f09f8c8d222c226e223a34327d"},
		{"customKey", nullptr,
			"504e4544014143474d0ca1a2a3a4a5a6a7a8a9aaabacfbeef1ccce8f5a09087348786b99b75076",
			"61"},
		{nullptr, GcmUnicodeKey,
			"504e4544014143474d0c000000000000000000000000326052d9ff1b757ed8810f5d6f87a7c021920eb09b82e47049efecf5094f6f5837691e9fb66539dfc47d434cc01b783527c4d62ae2d8163043f86dc7ac405b90971ceaa07134add2be50dfd60f8390572d9b05255f3097614e888fcca4",
			"4c696e65206f6e650a094c696e652074776f2077697468202271756f7465732220262073796d626f6c73203c3e2f5c20e28094207370616e73207365766572616c2041455320626c6f636b732e"},
		{"enigma", nullptr,
			"504e4544014143474d0c090807060504030201000102d2cc905e1cc396312f67a8be4c17fb43",
			""},
	};

	bool HexToBytes(const FString& Hex, TArray<uint8>& Out)
	{
		Out.Reset();
		if (Hex.Len() % 2 != 0)
		{
			return false;
		}

		auto Nibble = [](TCHAR C) -> int32
		{
			if (C >= TEXT('0') && C <= TEXT('9'))
			{
				return C - TEXT('0');
			}
			if (C >= TEXT('a') && C <= TEXT('f'))
			{
				return C - TEXT('a') + 10;
			}
			if (C >= TEXT('A') && C <= TEXT('F'))
			{
				return C - TEXT('A') + 10;
			}
			return -1;
		};

		Out.Reserve(Hex.Len() / 2);
		for (int32 Index = 0; Index < Hex.Len(); Index += 2)
		{
			const int32 Hi = Nibble(Hex[Index]);
			const int32 Lo = Nibble(Hex[Index + 1]);
			if (Hi < 0 || Lo < 0)
			{
				return false;
			}
			Out.Add(static_cast<uint8>((Hi << 4) | Lo));
		}
		return true;
	}

	FString VectorKey(const FGcmVector& Vector)
	{
		const char* Utf8 = Vector.KeyUtf8 != nullptr ? Vector.KeyUtf8 : reinterpret_cast<const char*>(Vector.KeyBytes);
		return FString(UTF8_TO_TCHAR(Utf8));
	}

	bool SameBytes(const TArray<uint8>& Left, const TArray<uint8>& Right)
	{
		return Left.Num() == Right.Num()
			&& (Left.Num() == 0 || FMemory::Memcmp(Left.GetData(), Right.GetData(), Left.Num()) == 0);
	}

	// PNED header: "PNED", version, 4-byte id, 1-byte metadata length, metadata, then body.
	bool SplitPned(const TArray<uint8>& Payload, TArray<uint8>& OutMetadata, TArray<uint8>& OutBody)
	{
		OutMetadata.Reset();
		OutBody.Reset();
		if (Payload.Num() < 10 || Payload[0] != 'P' || Payload[1] != 'N' || Payload[2] != 'E' || Payload[3] != 'D')
		{
			return false;
		}

		const int32 MetadataLen = Payload[9];
		if (Payload.Num() < 10 + MetadataLen)
		{
			return false;
		}

		OutMetadata.Append(Payload.GetData() + 10, MetadataLen);
		const int32 BodyLen = Payload.Num() - 10 - MetadataLen;
		if (BodyLen > 0)
		{
			OutBody.Append(Payload.GetData() + 10 + MetadataLen, BodyLen);
		}
		return true;
	}

	TScriptInterface<IPubnubCryptorInterface> AsCryptor(UObject* Cryptor)
	{
		TScriptInterface<IPubnubCryptorInterface> Interface;
		Interface.SetObject(Cryptor);
		Interface.SetInterface(Cast<IPubnubCryptorInterface>(Cryptor));
		return Interface;
	}

	UPubnubCryptoModule* MakeAesModule(const FString& Key, const TArray<TScriptInterface<IPubnubCryptorInterface>>& Additional)
	{
		UPubnubAesCryptor* Aes = NewObject<UPubnubAesCryptor>(GetTransientPackage());
		Aes->SetCipherKey(Key);
		UPubnubCryptoModule* Module = NewObject<UPubnubCryptoModule>(GetTransientPackage());
		if (!Module->InitCryptoModule(AsCryptor(Aes), Additional))
		{
			return nullptr;
		}
		return Module;
	}

	UPubnubCryptoModule* MakeAesModule(const FString& Key)
	{
		return MakeAesModule(Key, TArray<TScriptInterface<IPubnubCryptorInterface>>());
	}

	UPubnubCryptoModule* MakeLegacyModule(const FString& Key)
	{
		UPubnubLegacyCryptor* Legacy = NewObject<UPubnubLegacyCryptor>(GetTransientPackage());
		Legacy->UseRandomIV = true;
		Legacy->SetCipherKey(Key);
		UPubnubCryptoModule* Module = NewObject<UPubnubCryptoModule>(GetTransientPackage());
		if (!Module->InitCryptoModule(AsCryptor(Legacy), {}))
		{
			return nullptr;
		}
		return Module;
	}

	bool DecryptPayload(UPubnubCryptoModule* Module, const TArray<uint8>& Payload, TArray<uint8>& OutPlain)
	{
		OutPlain.Reset();
		uint8* Plain = nullptr;
		size_t PlainLen = 0;
		const pubnub_res_t Result = pubnub_crypto_module_decrypt(
			Module->GetCCoreModule(),
			Payload.GetData(),
			static_cast<size_t>(Payload.Num()),
			&Plain,
			&PlainLen);
		if (Result != PUBNUB_OK)
		{
			pubnub_crypto_module_free(Module->GetCCoreModule(), Plain);
			return false;
		}
		if (Plain != nullptr && PlainLen > 0)
		{
			OutPlain.Append(Plain, static_cast<int32>(PlainLen));
		}
		pubnub_crypto_module_free(Module->GetCCoreModule(), Plain);
		return true;
	}

	bool EncryptPayload(UPubnubCryptoModule* Module, const uint8* Plain, size_t PlainLen, TArray<uint8>& OutCipher)
	{
		OutCipher.Reset();
		uint8* Cipher = nullptr;
		size_t CipherLen = 0;
		const pubnub_res_t Result = pubnub_crypto_module_encrypt(Module->GetCCoreModule(), Plain, PlainLen, &Cipher, &CipherLen);
		if (Result != PUBNUB_OK || Cipher == nullptr || CipherLen == 0)
		{
			pubnub_crypto_module_free(Module->GetCCoreModule(), Cipher);
			return false;
		}
		OutCipher.Append(Cipher, static_cast<int32>(CipherLen));
		pubnub_crypto_module_free(Module->GetCCoreModule(), Cipher);
		return true;
	}
}

// Lives in this module so decryption uses the same static library that created the crypto module.
class FPubnubGcmTestBase : public FAutomationTestBase
{
public:
	FPubnubGcmTestBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPubnubGcmDecryptTest,
	FPubnubGcmTestBase,
	"Pubnub.aUnit.Crypto.GcmDecrypt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter);

bool FPubnubGcmDecryptTest::RunTest(const FString& Parameters)
{
	const FGcmVector& Hello = GcmVectors[0];
	TArray<uint8> HelloPayload;
	TArray<uint8> HelloPlain;
	TestTrue(TEXT("Hello payload hex"), HexToBytes(UTF8_TO_TCHAR(Hello.PayloadHex), HelloPayload));
	TestTrue(TEXT("Hello plain hex"), HexToBytes(UTF8_TO_TCHAR(Hello.PlainHex), HelloPlain));

	UPubnubGcmCryptor* Gcm = NewObject<UPubnubGcmCryptor>(GetTransientPackage());
	Gcm->SetCipherKey(VectorKey(Hello));

	const TArray<uint8> Identifier = IPubnubCryptorInterface::Execute_GetIdentifier(Gcm);
	TestEqual(TEXT("ACGM identifier size"), Identifier.Num(), 4);
	if (Identifier.Num() == 4)
	{
		TestEqual(TEXT("ACGM 0"), static_cast<int32>(Identifier[0]), static_cast<int32>('A'));
		TestEqual(TEXT("ACGM 1"), static_cast<int32>(Identifier[1]), static_cast<int32>('C'));
		TestEqual(TEXT("ACGM 2"), static_cast<int32>(Identifier[2]), static_cast<int32>('G'));
		TestEqual(TEXT("ACGM 3"), static_cast<int32>(Identifier[3]), static_cast<int32>('M'));
	}

	const FPubnubEncryptedData Encrypted = IPubnubCryptorInterface::Execute_Encrypt(Gcm, TEXT("Hello world"));
	TestTrue(TEXT("GCM encrypt returns no ciphertext"), Encrypted.EncryptedData.IsEmpty());

	TArray<uint8> Metadata;
	TArray<uint8> Body;
	TestTrue(TEXT("Split Hello PNED"), SplitPned(HelloPayload, Metadata, Body));
	TestEqual(TEXT("GCM nonce size"), Metadata.Num(), 12);

	FPubnubEncryptedData HelloEncrypted;
	HelloEncrypted.EncryptedData = UPubnubCryptoUtilities::Base64Encode(Body.GetData(), static_cast<size_t>(Body.Num()));
	HelloEncrypted.Metadata = UPubnubCryptoUtilities::Base64Encode(Metadata.GetData(), static_cast<size_t>(Metadata.Num()));
	const FString Decrypted = IPubnubCryptorInterface::Execute_Decrypt(Gcm, HelloEncrypted);
	TestEqual(TEXT("GCM cryptor decrypts Hello world"), Decrypted, UPubnubCryptoUtilities::ConvertBytesToString(HelloPlain.GetData(), static_cast<size_t>(HelloPlain.Num())));

	UPubnubGcmCryptor* WrongCryptor = NewObject<UPubnubGcmCryptor>(GetTransientPackage());
	WrongCryptor->SetCipherKey(TEXT("other-key"));
	TestTrue(TEXT("Wrong key decrypts to empty"), IPubnubCryptorInterface::Execute_Decrypt(WrongCryptor, HelloEncrypted).IsEmpty());

	for (const FGcmVector& Vector : GcmVectors)
	{
		TArray<uint8> Payload;
		TArray<uint8> Expected;
		TestTrue(TEXT("Payload hex"), HexToBytes(UTF8_TO_TCHAR(Vector.PayloadHex), Payload));
		TestTrue(TEXT("Plain hex"), HexToBytes(UTF8_TO_TCHAR(Vector.PlainHex), Expected));

		const FString Key = VectorKey(Vector);
		UPubnubCryptoModule* AesModule = MakeAesModule(Key);
		UPubnubCryptoModule* LegacyModule = MakeLegacyModule(Key);
		TestNotNull(TEXT("AES module"), AesModule);
		TestNotNull(TEXT("Legacy module"), LegacyModule);
		if (!AesModule || !LegacyModule)
		{
			continue;
		}

		TArray<uint8> AesPlain;
		TArray<uint8> LegacyPlain;
		TestTrue(TEXT("AES module decrypts GCM"), DecryptPayload(AesModule, Payload, AesPlain));
		TestTrue(TEXT("Legacy module decrypts GCM"), DecryptPayload(LegacyModule, Payload, LegacyPlain));
		TestTrue(TEXT("AES module plaintext"), SameBytes(AesPlain, Expected));
		TestTrue(TEXT("Legacy module plaintext"), SameBytes(LegacyPlain, Expected));
	}

	UPubnubCryptoModule* WrongModule = MakeAesModule(TEXT("other-key"));
	TestNotNull(TEXT("Wrong-key module"), WrongModule);
	if (WrongModule)
	{
		TArray<uint8> Ignored;
		TestFalse(TEXT("Wrong cipher key rejects the payload"), DecryptPayload(WrongModule, HelloPayload, Ignored));
	}

	TArray<uint8> Tampered = HelloPayload;
	Tampered.Last() ^= 0xff;
	UPubnubCryptoModule* EnigmaModule = MakeAesModule(TEXT("enigma"));
	TestNotNull(TEXT("Enigma module"), EnigmaModule);
	if (EnigmaModule)
	{
		TArray<uint8> Ignored;
		TestFalse(TEXT("Tampered tag is rejected"), DecryptPayload(EnigmaModule, Tampered, Ignored));

		const char* Text = "Hello world";
		uint8* Enc = nullptr;
		size_t EncLen = 0;
		const pubnub_res_t EncryptResult = pubnub_crypto_module_encrypt(
			EnigmaModule->GetCCoreModule(),
			reinterpret_cast<const uint8*>(Text),
			11,
			&Enc,
			&EncLen);
		TestEqual(TEXT("AES module encrypt status"), static_cast<int32>(EncryptResult), static_cast<int32>(PUBNUB_OK));
		TestTrue(TEXT("AES module encrypt length"), Enc != nullptr && EncLen >= 9);
		if (Enc != nullptr && EncLen >= 9)
		{
			TestTrue(TEXT("AES module encrypt is PNED"), FMemory::Memcmp(Enc, "PNED", 4) == 0);
			TestTrue(TEXT("AES module encrypt uses ACRH"), FMemory::Memcmp(Enc + 5, "ACRH", 4) == 0);
		}
		pubnub_crypto_module_free(EnigmaModule->GetCCoreModule(), Enc);
	}

	UPubnubCryptoModule* LegacyModule = MakeLegacyModule(TEXT("enigma"));
	TestNotNull(TEXT("Legacy encrypt module"), LegacyModule);
	if (LegacyModule)
	{
		const char* Text = "Hello world";
		uint8* Enc = nullptr;
		size_t EncLen = 0;
		const pubnub_res_t EncryptResult = pubnub_crypto_module_encrypt(
			LegacyModule->GetCCoreModule(),
			reinterpret_cast<const uint8*>(Text),
			11,
			&Enc,
			&EncLen);
		TestEqual(TEXT("Legacy module encrypt status"), static_cast<int32>(EncryptResult), static_cast<int32>(PUBNUB_OK));
		TestTrue(TEXT("Legacy module encrypt length"), Enc != nullptr && EncLen >= 4);
		if (Enc != nullptr && EncLen >= 4)
		{
			TestTrue(TEXT("Legacy module encrypt has no PNED header"), FMemory::Memcmp(Enc, "PNED", 4) != 0);
		}
		pubnub_crypto_module_free(LegacyModule->GetCCoreModule(), Enc);
	}

	UPubnubGcmCryptor* SuppliedGcm = NewObject<UPubnubGcmCryptor>(GetTransientPackage());
	SuppliedGcm->SetCipherKey(TEXT("other-key"));
	TArray<TScriptInterface<IPubnubCryptorInterface>> Supplied;
	Supplied.Add(AsCryptor(SuppliedGcm));
	UPubnubCryptoModule* SuppliedModule = MakeAesModule(TEXT("enigma"), Supplied);
	TestNotNull(TEXT("Module with a caller-supplied GCM cryptor"), SuppliedModule);
	if (SuppliedModule)
	{
		TArray<uint8> Ignored;
		TestFalse(TEXT("Caller-supplied GCM cryptor is the one that decrypts"), DecryptPayload(SuppliedModule, HelloPayload, Ignored));
	}

	UPubnubGcmCryptor* DefaultGcm = NewObject<UPubnubGcmCryptor>(GetTransientPackage());
	DefaultGcm->SetCipherKey(TEXT("enigma"));
	UPubnubCryptoModule* Rejected = NewObject<UPubnubCryptoModule>(GetTransientPackage());
	TestFalse(TEXT("GCM cannot be the default cryptor"), Rejected->InitCryptoModule(AsCryptor(DefaultGcm), {}));

	UPubnubGcmCryptor* SecondGcm = NewObject<UPubnubGcmCryptor>(GetTransientPackage());
	SecondGcm->SetCipherKey(TEXT("enigma"));
	UPubnubCryptoModule* Duplicate = NewObject<UPubnubCryptoModule>(GetTransientPackage());
	UPubnubAesCryptor* Aes = NewObject<UPubnubAesCryptor>(GetTransientPackage());
	Aes->SetCipherKey(TEXT("enigma"));
	TArray<TScriptInterface<IPubnubCryptorInterface>> TwoGcm;
	TwoGcm.Add(AsCryptor(DefaultGcm));
	TwoGcm.Add(AsCryptor(SecondGcm));
	TestFalse(TEXT("Only one GCM cryptor is accepted"), Duplicate->InitCryptoModule(AsCryptor(Aes), TwoGcm));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPubnubStandardCryptoModuleTest,
	FPubnubGcmTestBase,
	"Pubnub.aUnit.Crypto.StandardCryptoModule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter);

bool FPubnubStandardCryptoModuleTest::RunTest(const FString& Parameters)
{
	const char* Text = "Hello world";
	const size_t TextLen = 11;
	TArray<uint8> Expected;
	Expected.Append(reinterpret_cast<const uint8*>(Text), static_cast<int32>(TextLen));

	UPubnubCryptoModule* Aes = NewObject<UPubnubCryptoModule>(GetTransientPackage());
	UPubnubCryptoModule* Legacy = NewObject<UPubnubCryptoModule>(GetTransientPackage());
	// Static legacy IV on both. The AES-CBC module's legacy decryptor only reads the IV mode it was given.
	TestTrue(TEXT("AES-CBC module init"), Aes->InitAesCbcCryptoModule(TEXT("enigma"), false));
	TestTrue(TEXT("Legacy module init"), Legacy->InitLegacyCryptoModule(TEXT("enigma"), false));
	TestFalse(TEXT("Empty AES-CBC key"), Aes->InitAesCbcCryptoModule(TEXT("")));
	TestFalse(TEXT("Empty legacy key"), NewObject<UPubnubCryptoModule>(GetTransientPackage())->InitLegacyCryptoModule(TEXT("")));

	TArray<uint8> AesCipher;
	TArray<uint8> LegacyCipher;
	TestTrue(TEXT("AES-CBC encrypt"), EncryptPayload(Aes, reinterpret_cast<const uint8*>(Text), TextLen, AesCipher));
	TestTrue(TEXT("Legacy encrypt"), EncryptPayload(Legacy, reinterpret_cast<const uint8*>(Text), TextLen, LegacyCipher));
	TestTrue(TEXT("AES-CBC ciphertext is PNED"), AesCipher.Num() >= 9 && FMemory::Memcmp(AesCipher.GetData(), "PNED", 4) == 0);
	if (AesCipher.Num() >= 9)
	{
		TestTrue(TEXT("AES-CBC ciphertext uses ACRH"), FMemory::Memcmp(AesCipher.GetData() + 5, "ACRH", 4) == 0);
	}
	TestTrue(TEXT("Legacy ciphertext has no PNED header"), LegacyCipher.Num() >= 4 && FMemory::Memcmp(LegacyCipher.GetData(), "PNED", 4) != 0);

	TArray<uint8> LegacyAgain;
	TestTrue(TEXT("Second legacy encrypt"), EncryptPayload(Legacy, reinterpret_cast<const uint8*>(Text), TextLen, LegacyAgain));
	TestTrue(TEXT("Static legacy IV is deterministic"), SameBytes(LegacyCipher, LegacyAgain));

	TArray<uint8> FromAes;
	TArray<uint8> FromLegacy;
	TestTrue(TEXT("Legacy module decrypts AES-CBC"), DecryptPayload(Legacy, AesCipher, FromAes));
	TestTrue(TEXT("AES-CBC module decrypts legacy"), DecryptPayload(Aes, LegacyCipher, FromLegacy));
	TestTrue(TEXT("AES-CBC plaintext"), SameBytes(FromAes, Expected));
	TestTrue(TEXT("Legacy plaintext"), SameBytes(FromLegacy, Expected));

	TArray<uint8> GcmPayload;
	TArray<uint8> GcmPlain;
	TestTrue(TEXT("GCM payload hex"), HexToBytes(UTF8_TO_TCHAR(GcmVectors[0].PayloadHex), GcmPayload));
	TestTrue(TEXT("GCM plain hex"), HexToBytes(UTF8_TO_TCHAR(GcmVectors[0].PlainHex), GcmPlain));
	TArray<uint8> AesGcm;
	TArray<uint8> LegacyGcm;
	TestTrue(TEXT("AES-CBC module decrypts GCM"), DecryptPayload(Aes, GcmPayload, AesGcm));
	TestTrue(TEXT("Legacy module decrypts GCM"), DecryptPayload(Legacy, GcmPayload, LegacyGcm));
	TestTrue(TEXT("AES-CBC GCM plaintext"), SameBytes(AesGcm, GcmPlain));
	TestTrue(TEXT("Legacy GCM plaintext"), SameBytes(LegacyGcm, GcmPlain));

	return true;
}

#endif
