# Web demos

Three small web programs. For the server and client libraries themselves, read [docs/libraries/web_server.md](../../../docs/libraries/web_server.md) and the [HTTP guide](../../../docs/guides/http.md).

| File | What it is for | Status |
|---|---|---|
| [`weather/weather_data.obs`](weather/weather_data.obs) | turn a US weather forecast into an HTML page, from the network or from a saved file in `weather/data/` | compiles |
| [`test.obs`](test.obs) | fetch `https://www.example.com` over HTTPS | compiles; the certificate file path near the top is from the maintainer's machine, so change it |
| [`get_post.obs`](get_post.obs) | a request handler that serves [`in.html`](in.html) and saves an uploaded picture | **does not build as a program**: it has no `Main`, it is a handler class written for a hosting server |

## Run the weather page

From the `weather` folder, with one of the saved forecasts so that nothing is fetched:

```text
obc -src weather_data.obs -lib web_server,net_server,net,json,cipher,misc,regex
obr weather_data.obe data/holly_hills+co+anwe.json
```

It writes `data/out.html`, styled by `data/styles.css` with the icons in `data/images/`. Without an argument it asks for a location and fetches the forecast. `build.cmd` runs the same steps and opens the page (Windows).
