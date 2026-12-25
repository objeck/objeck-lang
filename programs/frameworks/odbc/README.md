# Database demos

Short SQL programs on `Database.ODBC`. Read [docs/libraries/odbc.md](../../../docs/libraries/odbc.md) first: it shows a complete program that creates its own table and takes a connection string.

Each program here expects an **ODBC data source that you have set up**, with the name, user and password written in the source. Edit the `Connection->New(...)` line to match yours.

```text
obc -src select.obs -lib odbc
obr select.obe
```

| File | What it is for | Data source | Status |
|---|---|---|---|
| [`select.obs`](select.obs) | read the rows of a `Person` table | `foo` | compiles |
| [`prepare.obs`](prepare.obs) | insert with a prepared statement | `udc` | compiles |
| [`update.obs`](update.obs) | run an update and report how many rows changed | `test` | compiles |
| [`sql_auth.obs`](sql_auth.obs) | store and check hashed passwords | `test` | **does not compile**: it uses an `Encryption` bundle that no longer exists (see [cipher](../../../docs/libraries/cipher.md)) |
