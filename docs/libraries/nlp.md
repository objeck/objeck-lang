# Natural language processing

**In plain words:** Programs that work with human language: splitting sentences, scoring a review, searching text. New to Objeck? [Start here](../GETTING_STARTED.md).

Work with text without a model or a network: split it into sentences and words, find the root of a word, score whether a review is positive, search documents for the one that answers a question, and compare strings.

| | |
|---|---|
| `use` | `System.NLP` |
| Compile with | `-lib nlp` |
| Needs | nothing |

## Example

Score two reviews, then search three documents. The program is [`nlp.obs`](../../programs/examples/libraries/nlp.obs):

```ruby
use System.NLP;

class Text {
  function : Main(args : String[]) ~ Nil {
    # score the mood of each sentence; it understands "not", "very" and "!"
    reviews := ["The food was great and the staff were friendly.", "The food was not great."];
    each(review in reviews) {
      "{$(SentimentAnalyzer->Classify(review))}: {$review}"->PrintLine();
    };

    # now search: which of these documents answers a question?
    documents := [
      "Cats are small furry pets that purr and chase mice.",
      "Dogs are loyal pets that love long walks in the park.",
      "The stock market fell sharply as investors sold shares."];

    # TF-IDF turns text into numbers that weigh unusual words more. The flags:
    # smooth the weights, normalize, drop common words, stem ("walks" = "walk")
    tfidf := TF_IDF->New(true, true, true, true);
    # learn the vocabulary from the documents
    tfidf->Fit(documents);
    query := tfidf->Transform("Where can I walk my dog?");
    # cosine similarity: 1 is the same direction, 0 is nothing in common
    each(i : documents) {
      score := TextSimilarity->CosineSimilarity(query, tfidf->Transform(documents[i]));
      "{$score:.3}  {$(documents[i])}"->PrintLine();
    };
  }
}
```

```text
$ obc -src nlp.obs -lib nlp
$ obr nlp.obe
positive: The food was great and the staff were friendly.
negative: The food was not great.
0.000  Cats are small furry pets that purr and chase mice.
0.551  Dogs are loyal pets that love long walks in the park.
0.000  The stock market fell sharply as investors sold shares.
```

"Not great" is read as negative, and only the dog document shares words with the question.

How it works:

- Sentiment adds up word scores, with rules for negation and emphasis.
- TF-IDF gives a word more weight when it is frequent in one document and rare in the others.
- TF-IDF matches shared words, not meaning. For meaning, use BERT embeddings (`nlp_onnx`, below).

## Split text into sentences, words and stems

```ruby
use System.NLP;

class Words {
  function : Main(args : String[]) ~ Nil {
    text := "Dr. Smith reached the lab early. She wasn't late!";

    # sentences: the period in "Dr." does not end one
    sentences := Tokenizer->SentenceTokenize(text);
    each(i : sentences) {
      "sentence: {$(sentences[i])}"->PrintLine();
    };

    # words, without punctuation
    words := Tokenizer->WordTokenize(sentences[1]);
    each(i : words) {
      "word: {$(words[i])}"->PrintLine();
    };

    # stems: different forms of a word become one key
    forms := ["connected", "connection", "connecting"];
    each(form in forms) {
      "{$form} -> {$(TextPreprocessor->Stem(form))}"->PrintLine();
    };
  }
}
```

```text
$ obc -src words.obs -lib nlp
$ obr words.obe
sentence: Dr. Smith reached the lab early.
sentence: She wasn't late!
word: She
word: wasn't
word: late
connected -> connect
connection -> connect
connecting -> connect
```

## Compare two strings

```ruby
use System.NLP;

class CompareText {
  function : Main(args : String[]) ~ Nil {
    # how many single-letter edits turn one word into another: a typo check
    edits := TextSimilarity->LevenshteinDistance("objeck", "object");
    "edits: {$edits}"->PrintLine();

    # how much two sentences' word sets overlap, from 0 to 1
    a := Tokenizer->WordTokenize("the build takes six minutes");
    b := Tokenizer->WordTokenize("the build takes an hour");
    "overlap: {$(TextSimilarity->JaccardSimilarity(a, b)):.2}"->PrintLine();
  }
}
```

```text
$ obc -src compare.obs -lib nlp
$ obr compare.obe
edits: 1
overlap: 0.43
```

## Main classes

| Class | What you do with it |
|---|---|
| `Tokenizer` | `SentenceTokenize`, `WordTokenize` |
| `TextPreprocessor` | `Stem` |
| `SentimentAnalyzer` | `Classify`, `AnalyzeCompound` |
| `TF_IDF` | `Fit`, `Transform` |
| `TextSimilarity` | cosine, Jaccard and Levenshtein comparisons |
| `SpellChecker`, `TextFeatures` | spelling suggestions and style measures |
| `BpeTokenizer`, `WordPieceTokenizer` | split text the way a language model does, from its vocabulary files |

## More

- [AI guide: natural language processing](../AI.md#natural-language-processing)
- Embeddings and classification with BERT models: [`nlp_onnx.obs`](../../core/compiler/lib_src/nlp_onnx.obs), [guide](../AI.md#bert-tokens-and-sentence-embeddings)
- A longer program: [`nlp_28.obs`](../../programs/deploy/nlp_28.obs), which ships with a release
- [API reference: `SentimentAnalyzer`](https://www.objeck.org/api/latest/system.nlp-sentimentanalyzer.html)
- Source: [`nlp.obs`](../../core/compiler/lib_src/nlp.obs)
