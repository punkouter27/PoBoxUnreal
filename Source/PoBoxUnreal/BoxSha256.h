#pragma once

#include "CoreMinimal.h"

/** SHA-256 (FIPS 180-4), lower-case hex. The sidecar's policy_sha256 and training_card_sha256 are SHA-256 (R10); the
 *  engine's SecureHash only offers SHA-1/MD5. Tested against the FIPS "abc" vector in BoxTests.cpp. */
namespace BoxSha256
{
	FString Hex(const uint8* Data, int64 Num);
	inline FString Hex(const TArray<uint8>& Bytes) { return Hex(Bytes.GetData(), Bytes.Num()); }
	/** Hash of a file's bytes; empty string if the file cannot be read. */
	FString HexFile(const FString& Path);
}
