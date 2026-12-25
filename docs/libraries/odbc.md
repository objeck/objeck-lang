# ODBC databases

**In plain words:** A database stores tables of information. SQL is the language for asking it questions, and ODBC connects your program to it. New to Objeck? [Start here](../GETTING_STARTED.md).

Run SQL against any database that has an ODBC driver (SQLite, PostgreSQL, MySQL, SQL Server and others):
create tables, query rows, bind values and commit transactions.

| | |
|---|---|
| `use` | `Database.ODBC` |
| Compile with | `-lib odbc` |
| Needs | an ODBC driver for your database; on Linux also unixODBC |

## Example

The program creates a `books` table, inserts two rows through a prepared statement and reads them back.
Run it against an empty database. Source: [`odbc.obs`](../../programs/examples/libraries/odbc.obs).

```ruby
use Database.ODBC;

class OdbcExample {
  function : Main(args : String[]) ~ Nil {
    # the connection string names the driver and the database
    conn_str := args->Size() > 0 ? args[0] : "Driver={SQLite3 ODBC Driver};Database=:memory:;";

    # using closes the connection however the block is left
    using(conn := Connection->New(conn_str)) {
      # a failed connection is not an exception: ask, then read why
      if(<>conn->IsOpen()) {
        "not connected: {$(conn->GetLastError())}"->PrintLine();
        return;
      };

      # Update runs statements that return no rows
      conn->Update("CREATE TABLE books (title VARCHAR(80), pages INTEGER)");

      # values are bound to the ? placeholders, never pasted into the SQL
      using(insert := conn->CreateParameterStatement("INSERT INTO books VALUES (?, ?)")) {
        insert->SetVarchar(1, "Dune");
        insert->SetInt(2, 412);
        insert->Update();

        # the same statement runs again with new values
        insert->SetVarchar(1, "Emma");
        insert->SetInt(2, 474);
        insert->Update();
      };

      # Select returns the rows; Next moves through them one at a time
      using(rows := conn->Select("SELECT title, pages FROM books ORDER BY pages")) {
        if(rows <> Nil) {
          while(rows->Next()) {
            title := rows->GetVarchar("title");
            pages := rows->GetInt("pages");
            "{$title}: {$pages}"->PrintLine();
          };
        }
        else {
          conn->GetLastError()->PrintLine();
        };
      };
    };
  }
}
```

```text
$ obc -src odbc.obs -lib odbc
$ obr odbc.obe "Driver={Microsoft Access Driver (*.mdb, *.accdb)};Dbq=C:\data\books.accdb;"
Dune: 412
Emma: 474
```

That run is on Windows with the Microsoft Access driver and an empty `books.accdb`. With no argument the
program asks for SQLite (`Driver={SQLite3 ODBC Driver};Database=:memory:;`); where that driver is not
installed it prints `not connected:` and the driver manager's message.

How it works:

1. `Connection->New(connection_string)`, or `New(dsn, user, password)` for a data source you have set up;
   check `IsOpen()`, and read `GetLastError()` if it is false.
2. `Update(sql)` runs statements that return no rows.
3. `CreateParameterStatement` with `?` placeholders keeps your values out of the SQL text.
4. `Select` returns a `ResultSet`; `Next()` moves to each row.
5. `using` closes connections, statements and result sets on every path.

## Make changes all at once or not at all

Turn auto-commit off, then `Commit` or `Rollback`:

```ruby
use Database.ODBC;

class Transfer {
  function : Main(args : String[]) ~ Nil {
    # the connection string comes from the command line
    using(conn := Connection->New(args[0])) {
      if(<>conn->IsOpen()) {
        conn->GetLastError()->PrintLine();
        return;
      };
      # a table with one account to work on
      conn->Update("CREATE TABLE accounts (name VARCHAR(20), balance INTEGER)");
      conn->Update("INSERT INTO accounts VALUES ('ada', 100)");

      # group the changes: nothing is kept until Commit
      conn->SetAutoCommit(false);
      conn->Update("UPDATE accounts SET balance = balance - 500 WHERE name = 'ada'");
      # the check failed, so undo the update
      conn->Rollback();
      Show(conn);

      # a change that is kept
      conn->Update("UPDATE accounts SET balance = balance - 30 WHERE name = 'ada'");
      conn->Commit();
      Show(conn);
    };
  }

  # read the balance back from the database
  function : Show(conn : Connection) ~ Nil {
    using(rows := conn->Select("SELECT balance FROM accounts WHERE name = 'ada'")) {
      if(rows <> Nil & rows->Next()) {
        balance := rows->GetInt(1);
        "balance: {$balance}"->PrintLine();
      };
    };
  }
}
```

```text
$ obc -src transfer.obs -lib odbc
$ obr transfer.obe "Driver={Microsoft Access Driver (*.mdb, *.accdb)};Dbq=C:\data\bank.accdb;"
balance: 100
balance: 70
```

The first update was undone and the second kept. Run it against an empty database.

## See what a table holds

Ask the driver for a table's columns:

```ruby
use Database.ODBC;

class Schema {
  function : Main(args : String[]) ~ Nil {
    using(conn := Connection->New(args[0])) {
      if(<>conn->IsOpen()) {
        conn->GetLastError()->PrintLine();
        return;
      };
      # make a table to look at
      conn->Update("CREATE TABLE books (title VARCHAR(80), pages INTEGER)");

      # ask the driver which columns the table has
      columns := conn->GetColumns("books");
      if(columns <> Nil) {
        each(column in columns) {
          column->PrintLine();
        };
      };
    };
  }
}
```

```text
$ obc -src columns.obs -lib odbc
$ obr columns.obe "Driver={Microsoft Access Driver (*.mdb, *.accdb)};Dbq=C:\data\library.accdb;"
title:VARCHAR
pages:INTEGER
```

Each entry is the column name and type. `GetTables` lists the tables.

## Main classes

| Class | What you do with it |
|---|---|
| `Connection` | connect (`IsOpen`, `GetLastError`, `Close`), run SQL (`Update`, `Select`, `CreateParameterStatement`), manage transactions (`SetAutoCommit`, `Commit`, `Rollback`) and inspect (`GetTables`, `GetColumns`) |
| `ParameterStatement` | bind values (`SetInt`, `SetBigInt`, `SetDouble`, `SetVarchar`, `SetDate`, `SetTimestamp`, `SetBytes`), then `Update` or `Select` |
| `ResultSet` | walk rows (`Next`) and read columns (`GetInt`, `GetBigInt`, `GetDouble`, `GetVarchar`, `GetDate`, `GetTimestamp`, `GetBytes`, `IsNull`) |

## More

- [`odbc_21.obs`](../../programs/deploy/odbc_21.obs): uses a named data source and explains how to set one up
- [`programs/frameworks/odbc`](../../programs/frameworks/odbc/): short programs that select, insert with a prepared statement and update
- [Query.Structured](../guides/query.md): join ODBC tables with CSV and JSON (`query_odbc`)
- [API reference: `Connection`](https://www.objeck.org/api/latest/database.odbc-connection.html)
- Source: [`odbc.obs`](../../core/compiler/lib_src/odbc.obs)
