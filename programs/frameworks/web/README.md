# Web demo

One program that turns a US weather forecast into an HTML page. For the server and client libraries themselves, read [docs/libraries/web_server.md](../../../docs/libraries/web_server.md) and the [HTTP guide](../../../docs/guides/http.md).

## Run the weather page

[`weather/weather_data.obs`](weather/weather_data.obs) reads the forecast from the network or from the saved file in `weather/data/`. From the `weather` folder, with the saved forecast so that nothing is fetched:

```text
obc -src weather_data.obs -lib web_server,net_server,net,json,cipher,misc,regex
obr weather_data.obe data/holly_hills+co+anwe.json
```

It writes `data/out.html`, styled by `data/styles.css` with the icons in `data/images/`. Without an argument it asks for a location and fetches the forecast.
