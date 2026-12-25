# Encryption and hashing

**In plain words:** Turn data into something unreadable, and back again with the right passphrase. A hash is a short fingerprint of data. New to Objeck? [Start here](../GETTING_STARTED.md).

Fingerprint data, encode it as Base64, and encrypt it with a passphrase so it can be stored or sent safely.

| | |
|---|---|
| `use` | `Cipher` |
| Compile with | `-lib cipher` |
| Needs | nothing |

## Example

The program hashes, encodes and round-trips a message. Source: [`cipher.obs`](../../programs/examples/libraries/cipher.obs).

```ruby
use Cipher;

class CipherExample {
  function : Main(args : String[]) ~ Nil {
    # every function here works on bytes
    data := "Objeck"->ToByteArray();
    # a hash is a fixed-size fingerprint of the data
    "sha-256: {$(Hash->SHA256(data)->ToHexString())}"->PrintLine();

    # Base64 writes bytes as plain text; it hides nothing
    encoded := Encrypt->Base64(data);
    "base64: {$encoded}"->PrintLine();
    "decoded: {$(String->New(Decrypt->Base64(encoded)))}"->PrintLine();

    # AES-256-GCM: the real key is derived from your passphrase, and the output
    # changes on every run because the salt and nonce are random
    key := "correct horse battery staple"->ToByteArray();
    secret := Encrypt->AES256(key, "meet at noon"->ToByteArray());
    plain := Decrypt->AES256(key, secret);
    "decrypted: {$(String->New(plain))}"->PrintLine();

    # a wrong passphrase, or altered data, gives Nil rather than garbage
    wrong := Decrypt->AES256("not the key"->ToByteArray(), secret);
    "wrong key gives Nil: {$(wrong = Nil)}"->PrintLine();
  }
}
```

```text
$ obc -src cipher.obs -lib cipher
$ obr cipher.obe
sha-256: 78c0bf66e6f13c580d087650cb318ea825261dda2f277f4762814d939ee872be
base64: T2JqZWNr
decoded: Objeck
decrypted: meet at noon
wrong key gives Nil: true
```

The last line shows a wrong passphrase yields nothing rather than scrambled text.

How it works:

1. Everything works on `Byte[]`: `ToByteArray()` makes bytes from a string, `String->New(bytes)` goes back.
2. `Hash->SHA256` returns a digest; `ToHexString()` prints it.
3. `Encrypt->Base64` and `Decrypt->Base64` convert bytes to text and back. Base64 is not encryption.
4. `Encrypt->AES256` is AES-256-GCM with a PBKDF2-derived key and a random salt and nonce, so the same text
   encrypts differently every time.

## Detect a changed file

`SHA256File` hashes a file without you reading it:

```ruby
use Cipher;
use System.IO.Filesystem;

class Fingerprint {
  function : Main(args : String[]) ~ Nil {
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_data.txt";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    FileWriter->WriteFile(path, "version 1");
    # record the file's fingerprint
    before := Hash->SHA256File(path)->ToHexString();

    # someone edits the file
    FileWriter->WriteFile(path, "version 2");
    # compare it later: any change gives a different one
    after := Hash->SHA256File(path)->ToHexString();

    "unchanged: {$(before->Equals(after))}"->PrintLine();
    File->Delete(path);
  }
}
```

```text
$ obc -src fingerprint.obs -lib cipher
$ obr fingerprint.obe
unchanged: false
```

Keep the first value somewhere the file's writer cannot change it.

## Store an encrypted value as text

Encrypt, then Base64 the result:

```ruby
use Cipher;

class SecretText {
  function : Main(args : String[]) ~ Nil {
    key := "a long passphrase"->ToByteArray();

    # encrypt, then Base64 so the result fits a text file or database column
    stored := Encrypt->Base64(Encrypt->AES256(key, "card ends 4242"->ToByteArray()));

    # reverse the two steps to read it
    plain := Decrypt->AES256(key, Decrypt->Base64(stored));
    if(plain <> Nil) {
      String->New(plain)->PrintLine();
    };
  }
}
```

```text
$ obc -src secret_text.obs -lib cipher
$ obr secret_text.obe
card ends 4242
```

`Decrypt->AES256` returns `Nil` for a wrong passphrase or altered data, so test before using the result.
`MD5` and `SHA1` are provided for compatibility, not for security.

## Main classes

| Class | What you do with it |
|---|---|
| `Hash` | fingerprint data: `SHA256`, `SHA512`, `SHA256File`, `SHA1`, `MD5`, `RIPEMD160` |
| `Encrypt` | protect or encode: `AES256(passphrase, data)`, `Base64` |
| `Decrypt` | reverse it: `AES256(passphrase, data)`, `Base64` |

## More

- [`strings_10.obs`](../../programs/deploy/strings_10.obs): hashing and Base64 among string work
- [Security model](../SECURITY_MODEL.md)
- [API reference: `Encrypt`](https://www.objeck.org/api/latest/cipher-encrypt.html)
- Source: [`cipher.obs`](../../core/compiler/lib_src/cipher.obs)
