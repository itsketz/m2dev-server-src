// [G-11] Teil 3: common/delete_code.h - Format, Pruefung, Altbestand, gemeinsamer Testvektor mit der
// Website (PHP hash_hmac, starworld2 tests/dc_vector.php) und Python (hmac). Aufruf: tests/unit/run.sh
// Der Pepper hier ist ein oeffentlicher Testwert, kein Geheimnis.
#include <cstdio>
#include <cstring>
#include <string>

#include "common/delete_code.h"

static int s_iFail = 0;
static void Check(const char* c_pszName, bool bOk)
{
	printf("%s %s\n", bOk ? "ok  " : "FAIL", c_pszName);
	if (!bOk)
		++s_iFail;
}

int main()
{
	if (sodium_init() < 0)
		return 2;

	const std::string stPepper = "m2dc-test-vector-pepper-not-a-secret-0001";
	unsigned char abSalt[dcode::kSaltBytes];
	for (size_t i = 0; i < sizeof(abSalt); ++i)
		abSalt[i] = (unsigned char) i;

	// gemeinsamer Testvektor (gleiche Werte in der Website und in Documents/db.md 4b)
	static const char kVector[] = "dc1$f4619cf2$000102030405060708090a0b0c0d0e0f$b42fc3f9a321c496171ce6d35aaa839d89fc4393e146ac6b35b9a4ed99f0875a";
	static const char kVectorNoPepper[] = "dc1$00000000$000102030405060708090a0b0c0d0e0f$9b62ce47dc266d522a9b47232e9e8986c7f92b78a3a7e24ef54126da34f97607";

	const std::string stVec = dcode::HashWithSalt(stPepper, "VectorUser", "0123456", abSalt);
	Check("Testvektor mit Pepper (Login VectorUser, Code 0123456, Salz 00..0f)", stVec == kVector);
	Check("Testvektor ohne Pepper", dcode::HashWithSalt(std::string(), "vectoruser", "0123456", abSalt) == kVectorNoPepper);
	Check("Laenge 110", stVec.size() == dcode::kStoredLength);

	char szId[9];
	dcode::KeyId(stPepper, szId);
	Check("Schluessel-ID f4619cf2", !strcmp(szId, "f4619cf2"));
	dcode::KeyId(std::string(), szId);
	Check("Schluessel-ID ohne Pepper 00000000", !strcmp(szId, "00000000"));

	bool bUp = false;
	const char* kId = "f4619cf2";
	Check("Vektor: richtiger Code", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruser", "0123456", &bUp) == dcode::EVerify::MATCH && !bUp);
	Check("Vektor: falscher Code", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruser", "0123457", &bUp) == dcode::EVerify::MISMATCH);
	Check("Vektor: anderer Login (Bindung)", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruse", "0123456", &bUp) == dcode::EVerify::MISMATCH);
	Check("Vektor: Code mit Zusatz (8 Zeichen)", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruser", "01234567", &bUp) == dcode::EVerify::MISMATCH);
	Check("Vektor: Code zu kurz", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruser", "012345", &bUp) == dcode::EVerify::MISMATCH);
	Check("Vektor: Nicht-Ziffern", dcode::Verify(stPepper, kId, kVector, nullptr, "vectoruser", "01234a6", &bUp) == dcode::EVerify::MISMATCH);
	Check("anderer Pepper -> SERVER_ERROR", dcode::Verify("other-pepper-0123456789abcdef0123456789", "11112222", kVector, nullptr, "vectoruser", "0123456", &bUp) == dcode::EVerify::SERVER_ERROR);
	Check("ohne Pepper gespeichert, Pepper gesetzt -> MATCH + Upgrade",
			dcode::Verify(stPepper, kId, kVectorNoPepper, nullptr, "vectoruser", "0123456", &bUp) == dcode::EVerify::MATCH && bUp);
	Check("unbekanntes Format -> SERVER_ERROR", dcode::Verify(stPepper, kId, "dc2$abc", nullptr, "vectoruser", "0123456", &bUp) == dcode::EVerify::SERVER_ERROR);
	std::string stBad = kVector; stBad[20] = 'G';
	Check("kein Hex im Salz -> SERVER_ERROR", dcode::Verify(stPepper, kId, stBad.c_str(), nullptr, "vectoruser", "0123456", &bUp) == dcode::EVerify::SERVER_ERROR);

	// Altbestand social_id
	Check("Klartext 7 Ziffern richtig -> MATCH + Upgrade", dcode::Verify(stPepper, kId, nullptr, "7654321", "x", "7654321", &bUp) == dcode::EVerify::MATCH && bUp);
	Check("Klartext 13 Ziffern: letzte 7", dcode::Verify(stPepper, kId, "", "1234567654321", "x", "7654321", &bUp) == dcode::EVerify::MATCH && bUp);
	Check("Klartext falsch", dcode::Verify(stPepper, kId, nullptr, "7654321", "x", "7654320", &bUp) == dcode::EVerify::MISMATCH && !bUp);
	Check("kein Code gesetzt -> MISMATCH", dcode::Verify(stPepper, kId, nullptr, "", "x", "0000000", &bUp) == dcode::EVerify::MISMATCH);
	Check("Hash hat Vorrang vor social_id", dcode::Verify(stPepper, kId, kVector, "7654321", "vectoruser", "7654321", &bUp) == dcode::EVerify::MISMATCH);

	// Zufallssalz
	const std::string a = dcode::Hash(stPepper, "user1", "0000001"), b = dcode::Hash(stPepper, "user1", "0000001");
	Check("Hash: neues Salz je Aufruf", a != b && a.size() == 110 && b.size() == 110);
	Check("Hash: pruefbar", dcode::Verify(stPepper, kId, a.c_str(), nullptr, "USER1", "0000001", &bUp) == dcode::EVerify::MATCH);
	Check("Hash: ungueltiger Code -> leer", dcode::Hash(stPepper, "user1", "12345").empty());
	char szCode[8];
	dcode::Generate(szCode, sizeof(szCode));
	Check("Generate: 7 Ziffern", dcode::IsValidCode(szCode));
	Check("Hash enthaelt den Code nicht", a.find("0000001") == std::string::npos);

	printf(s_iFail ? "FAIL unit: delete_code (%d)\n" : "PASS unit: delete_code\n", s_iFail);
	return s_iFail ? 1 : 0;
}
