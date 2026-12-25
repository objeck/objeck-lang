# OAuth client

**In plain words:** The "sign in with another account" step: your program gets a temporary pass instead of the password. New to Objeck? [Start here](../GETTING_STARTED.md).

Sign a user in to an OAuth 2.0 service from a desktop program and get the access token its API wants.

| | |
|---|---|
| `use` | `System.IO.Net.OAuth` |
| Compile with | `-lib net_server,net,json,cipher` |
| Needs | nothing for the token object; to sign in, a client file from your provider |

## Example

Run with no argument, the program shows the token object's rules. Given a client file, it signs in. Source: [`oauth.obs`](../../programs/examples/libraries/oauth.obs).

```ruby
use System.IO.Net.OAuth;

class OAuthExample {
  function : Main(args : String[]) ~ Nil {
    # a token is the access key, the key that renews it, and a lifetime in seconds
    token := OAuthToken->New("access-123", "refresh-456", 3600, "openid");
    "expired: {$(token->IsExpired())}"->PrintLine();
    # replace it, as a renewal does; the lifetime starts again from now
    token->Set("access-789", 0, "openid email");
    # a program may compare or send a token, but should not print or log one
    replaced := <>token->GetAccessToken()->Equals("access-123");
    "token replaced: {$replaced}"->PrintLine();
    "scope: {$(token->GetScope())}"->PrintLine();
    "expired after a 0 second lifetime: {$(token->IsExpired())}"->PrintLine();

    # signing in needs a real client file, so it is opt-in
    if(args->Size() = 1) {
      SignIn(args[0]);
    };
  }

  function : SignIn(client_file : String) ~ Nil {
    # scopes say what the program is asking permission to do
    scopes := ["https://www.googleapis.com/auth/drive.readonly"];
    # the client file identifies your program to the provider
    client := OAuthClient->New(client_file, scopes);
    # prints a sign-in URL and waits for the browser to come back
    token := client->GetToken();
    if(token <> Nil) {
      "signed in, token expires in {$(token->GetExpiresIn())} seconds"->PrintLine();
    }
    else {
      "sign-in failed"->PrintLine();
    };
  }
}
```

```text
$ obc -src oauth.obs -lib net_server,net,json,cipher
$ obr oauth.obe
expired: false
token replaced: true
scope: openid email
expired after a 0 second lifetime: true
```

The token is valid for its hour, and expired once given a lifetime of 0 seconds. The sign-in flow
(`obr oauth.obe client_secret.json`) is compiled but was not run for this page: it needs a registered client
and a browser.

How it works:

1. Register a desktop ("installed") application with your provider and download its client file: JSON with
   an `installed` object holding `client_id`, `client_secret`, `auth_uri`, `token_uri` and one entry in
   `redirect_uris`, whose port your program listens on.
2. `OAuthClient->New(file, scopes)->GetToken()` prints a URL, waits for the browser to come back and
   exchanges the code for a token.
3. Later calls to `GetToken()` on the same client return that token while it is valid, and renew it with the
   refresh token when it expires. The token is held in memory.

## Keep a token between runs

Save the access token with its expiry time so the user is not asked to sign in every run:

```ruby
use System.IO.Net.OAuth;
use System.IO.Filesystem;

class SaveToken {
  function : Main(args : String[]) ~ Nil {
    # keep the access token together with the time it expires
    saved := OAuthToken->FormatNewToken("access-123", 3600);
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_token.dat";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    FileWriter->WriteFile(path, saved);

    # on the next run: the token comes back while it has more than two
    # minutes left, otherwise Nil, and you sign in again
    token := OAuthToken->ReadTokenFormat(FileReader->ReadFile(path));
    # say that it came back, never what it is: a token in a log can be used by anyone
    "reused: {$(token <> Nil)}"->PrintLine();

    stale := OAuthToken->ReadTokenFormat(OAuthToken->FormatNewToken("old", 60));
    "nearly expired token is Nil: {$(stale = Nil)}"->PrintLine();

    File->Delete(path);
  }
}
```

```text
$ obc -src save_token.obs -lib net_server,net,json,cipher
$ obr save_token.obe
reused: true
nearly expired token is Nil: true
```

Store the file where only the user can read it: anyone holding the token can use the account within its
scopes.

## Call an API with the token

Send the token in the `Authorization` header. This one is compiled with this release; running it needs a
client file, so no output is shown:

```ruby
use Web.HTTP;
use Collection;
use System.IO.Net.OAuth;

class CallApi {
  function : Main(args : String[]) ~ Nil {
    # ask only for what the program needs; this scope lists file details
    scopes := ["https://www.googleapis.com/auth/drive.metadata.readonly"];
    # signs in through the browser; Nil if that fails
    token := OAuthClient->New("client_secret.json", scopes)->GetToken();
    if(token = Nil) {
      "not signed in"->PrintLine();
      return;
    };

    # the access token travels in the Authorization header
    headers := Map->New()<String, String>;
    headers->Insert("Authorization", "Bearer {$(token->GetAccessToken())}");

    # an ordinary HTTPS request to the provider's API
    url := Url->New("https://www.googleapis.com/drive/v3/files");
    response := HttpsClient->QuickGet(url, headers);
    if(response <> Nil) {
      "status {$(response->GetCode())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src call_api.obs -lib net_server,net,json,cipher
```

The scope decides which API calls the token allows; take the names from your provider's documentation.

## Main classes

| Class | What you do with it |
|---|---|
| `OAuthClient` | sign in: `New(client_file, scopes)`, `GetToken` |
| `OAuthToken` | read a token (`GetAccessToken`, `GetRefreshToken`, `GetExpiresIn`, `GetScope`, `IsExpired`), replace it (`Set`), save and reload it (`FormatNewToken`, `ReadTokenFormat`) |

## More

- [HTTP client and web server guide](../guides/http.md): making the API calls
- [`oauth_test.obs`](../../programs/regression/oauth_test.obs): the token object's rules
- [API reference: `OAuthClient`](https://www.objeck.org/api/latest/system.io.net.oauth-oauthclient.html)
- Source: [`net_server.obs`](../../core/compiler/lib_src/net_server.obs)
