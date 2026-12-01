# REVIEW.md

Review instructions for the PubNub Unreal Engine SDK. The review action provides the general procedure, the severity definitions, the finding format with examples, and the handling of earlier findings. This file only holds what is specific to this repository.

## Scope

- Paths are relative to the repository root, which is the plugin root.
- Code wins when a comment and the implementation disagree. Cite the code.
- Trace a production change from the public entry point through validation, the C call, the result, and tests.
- Search for related declarations, macros, samples, and release metadata outside the diff.

## Writing findings

Write the way a helpful teammate would in a code review: plain words, say what you noticed and why it matters, then suggest a fix. Explain, don't just assert.

Flag an issue only when this diff introduced it, it is concrete, and the author would fix it. Skip speculative concerns and pre-existing problems.

## Review checklist

### Public API

Customers use `Source/PubnubLibrary/Public`. Blueprint entry points are `UFUNCTION(BlueprintCallable)`. C++ also gets a native-delegate overload and, where the peer has it, an async overload with no callback. `meta = (AutoCreateRefTerm = "...")` on the Blueprint async function.

- `UPubnubSubsystem` only creates, finds, and destroys clients (`CreatePubnubClient`, `GetPubnubClient`, `DestroyPubnubClient`). New PubNub work goes on `UPubnubClient`. If that family already exists on an entity, add a thin wrapper that passes `EntityID` into the client. Those wrappers stop at the client. Subscription lifecycle stays in `PubnubSubscription.cpp`.
- `UPubnubSubscription::Subscribe` is the subscription API. `SubscribeToChannel`, `SubscribeToGroup`, and `OnMessageReceived` are the older client-wide API. Extend the one the change is about. A third subscribe path is `major`.
- Settings, page, and result structs live in `PubnubStructLibrary.h`. Enums live in `PubnubEnumLibrary.h`. New identifiers use the `FPubnub` / `EPubnub` / `UPubnub` prefixes already in the file being edited.
- Reordering existing `UENUM` values is `major`.
- `Public/FunctionLibraries/PubnubInternalUtilities.h` is not a customer API. A new `UFUNCTION` there is `major`.
- Blocking names have no suffix (`PublishMessage`). Non-blocking names end in `Async`. Match the nearest peer. Do not add a new thread, service object, result base, or abstraction for one call.
- A change to a `UFUNCTION`, `UPROPERTY`, or other customer-visible signature, default, or result shape that makes existing Blueprint or C++ callers fail, or that changes the meaning, is `major`.

### Breaking changes

Breaking changes may be intentional, but must be declared in the pull request description.

- API break: removal, renaming, or retyping of a public symbol; a changed result struct; a parameter added, removed, or reordered; a reordered `UENUM`.
- Behavior break: a changed default, limit, ordering guarantee, error text, or callback thread.
- The release bot owns `VersionName` in `PubnubLibrary.uplugin`, the version macros in `Source/PubnubLibrary/Public/PubnubLibraryVersion.h`, and `version` / `changelog` in `.pubnub.yml`. Do not report a missing version bump or changelog entry.
- Report one `high` finding for all undeclared source or behavior breaks. Anchor it to the most significant, and name the others.

### Threading and lifetime

- Core network work goes in the existing `*_priv` function on `UPubnubClient`. The public sync method checks initialization and calls `_priv`. Async methods only queue that call. A second copy of that logic on the sync method is `major`.
- The three public async overloads follow `PublishMessage`: the Blueprint overload binds a lambda onto the native delegate, the native overload checks the client and queues `_priv`, and the no-callback overload queues `_priv` and drops the result.
- Queued work uses the client's `FPubnubFunctionThread`, created in `InitWithConfig`. Do not spawn another thread for a single API. From a queued lambda, call `_priv`. Do not queue async-from-async.
- `PUBNUB_TRY_LOCK_MUTEX_*` holds `PubnubOperationMutex` for the whole `_priv` call, including the wait. A second REST call on that client fails with "Another Pubnub operation is in progress." That failure is intentional. Do not release the lock before `pubnub_future_release`. Subscribe registration uses `SubscriptionsMutex`, not this lock.
- `_priv` follows `PublishMessage_priv`: log inputs, empty-field macros, the operation mutex, `FUTF8StringHolder` for every string the C call reads, `PUBNUB_*_OPTS_INIT`, a future local named `operation_future`, the await macro, result accessors only after a successful await, then `pubnub_future_release`. A holder that dies before the await returns is a use-after-free and is `major`.
- Create `UObject`s with `UPubnubInternalUtilities::SafeNewObject`. `NewObject` from a background thread is `major`.
- Captures queued onto a function thread use `TWeakObjectPtr` and return when it is invalid.
- `CallPubnubDelegate` posts onto the game thread. Subscribe listeners copy the event in the C callback, then `AsyncTask` to the game thread before touching a `UObject`. A Blueprint delegate invoked on the C callback thread is `major`.
- User-facing failures go through the existing result structs. Do not throw. Copy the peer's macros for "not initialized", empty fields, and failed steps.

### Crypto

- `FPubnubConfig::CryptoModule` is fixed at `InitWithConfig`. The client borrows the module until the context is destroyed. Init refuses to run again while borrowed.
- `InitAesCbcCryptoModule` and `InitLegacyCryptoModule` build the standard set for one cipher key: AES-CBC, legacy, and AES-256-GCM decryption. The named method chooses the encrypting cryptor. `bUseRandomIV` applies to the legacy cryptor. AES-CBC encryption always uses a random IV.
- `UPubnubAesCryptor` and `UPubnubLegacyCryptor` can be the default cryptor. `UPubnubGcmCryptor` decrypts AES-256-GCM (identifier "ACGM") and cannot encrypt, so it cannot be the default. `InitCryptoModule` accepts at most four additional cryptors, registers one GCM cryptor when the caller does not pass one, and rejects a second GCM cryptor and custom cryptors.
- Crypto changes preserve nonce uniqueness, authentication checks, ciphertext layout, and compatibility with existing payloads. Decryption failures stay generic. Do not recommend replacing a compatibility cryptor unless the change makes it less safe.
- A crypto behavior change comes with a test. `RecreateClient` exists because crypto cannot be changed on a live client.

### Security

- `UPubnubLogUtilities::MaskSecretKeyForLog` keeps the first 8 characters of `SecretKey` and appends the length. New logs of secret keys, auth tokens, cipher keys, or signed URLs must not print the raw value.
- `SecretKey` is applied only at creation and is server-only. Do not add a setter for it. Client apps use `SetAuthToken`.
- No real keys or tokens in the diff, including tests and samples. Tests use `PN_PUB_KEY`, `PN_SUB_KEY`, `PN_SEC_KEY`, and the `_PAM` variants, and fall back to `demo`. Samples use `demo`.
- Do not edit `Source/ThirdParty/sdk` sources unless the change is a C library drop. Shipped link flags live in `Source/ThirdParty/sdk/PubNubModule/PubNubModule.Build.cs`.

### Build and release integrity

CI does not catch these.

- Keep the engine's default C++ standard. Setting `CppStandard` or `/std:c++20`, or using a designated initializer, is `major`.
- A hand edit of release metadata is `minor`: `PubnubLibrary.uplugin` `VersionName`, `PubnubLibraryVersion.h`, or `version` / `changelog` in `.pubnub.yml`. The Chat SDK compile-depends on `PUBNUB_LIBRARY_VERSION`. Do not reconcile a mismatch unless the pull request is a release.
- Every new plugin source file starts with `// Copyright 2026 PubNub Inc. All Rights Reserved.` A missing line is `nitpick`.

### Subscriptions

- `Subscribe` and `SubscribeToChannel` succeeding means the subscription was registered locally. Connection and failure arrive later on `UPubnubClient::OnSubscriptionStatusChanged`.
- `UPubnubSubscription` outlives the entity it was created from. Unsubscribe does not destroy the object. Do not free a C subscription pointer that another wrapper still has registered.
- Listener user-data is retired and released with the context. Do not `delete` it from the callback.

### Tests

Tests are Unreal automation tests in `Source/PubnubLibraryTests`. They use the public API.

- A bug fix or behavior change comes with a test that would fail without it. A miss is `major`. Comments, formatting, renames, and generated files do not need a new test.
- Unit tests that do not need a client: `IMPLEMENT_SIMPLE_AUTOMATION_TEST`, names `Pubnub.aUnit.*`.
- Client tests: `IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST` on `FPubnubAutomationTestBase`, names `Pubnub.Integration.*`. `InitTest()` first and `CleanUp()` last. `InitTestWithPAM(true)` is for admin calls that need the secret key. Other PAM tests leave the secret unset and use a token.
- Network tests schedule `FDelayedFunctionLatentCommand` / `FWaitUntilLatentCommand` and return true from `RunTest`. Do not block `RunTest` on a live subscribe. A publish is not receivable until the handshake lists that channel or group (`FPubnubHandshakeTracker`, `FWaitForPubnubHandshakeCommand`). `PSS_Connected` and `PSS_SubscriptionChanged` both count.
- Channel names start with `UE_SDK_`.
- Do not report that tests were not executed. `FPubnubAutomationTestBase` suppresses log errors and warnings on purpose. Do not treat an expected SDK error log as a test failure.

### Samples

`Source/PubnubLibraryTests/Private/Samples` is the consumer-facing sample. Each sample is self-contained and uses the public API.

- Preserve `// snippet.` and `// snippet.end` markers and IDs. `// snippet.hide` / `// snippet.show` wrap compilation scaffolding only.
- No real secret keys. Demo keys stay as the nearest sample has them.
- Add a snippet for new public API in the matching sample file when that file is the consumer-facing sample for the area.

### Public comments

Public headers are read by customers in the editor and in generated docs.

- Say what the caller does and what they get back. Say whether the call blocks on the network (`Blocking:`) or only touches local state (`Local:`).
- Name a parameter only when the type does not make it obvious, or when a default is surprising.
- Do not mention the C library, its types, or its functions.
- The synchronous method carries the behavior. Each async overload is one short note that it is non-blocking, plus the callback parameter. Do not paste the same paragraph onto all three overloads.
- Wording and punctuation problems in shipped comments are `nitpick`.
- `README.md` needs an update when the diff changes a fact it states or a public step it shows. A new call that follows existing peers does not need a new paragraph.

## Do not report

- Formatting, include order, and line length.
- Taste and vague suggestions: naming preferences, extra abstractions, and performance concerns without a concrete hot path.
- Missing version bumps and changelog edits. The release pipeline owns them.
- Build and test failures already reported by required CI.
- Pre-existing issues the diff did not introduce.
- `Source/ThirdParty/sdk` contents that this diff did not change.
