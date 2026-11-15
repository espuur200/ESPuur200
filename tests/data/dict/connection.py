#!/usr/bin/env python3
"""Write connection_single_column.txt for the test dictionary.

The costs are made up: low where Japanese grammar lets two kinds of word
follow each other, high where it does not. Run it in this folder after
changing id.def or the rules below.
"""

IDS = 17
BOS, NOUN, SAHEN, NAME, CASE, TOPIC, VERB_I, SURU, MASU, TA, PREFIX, STOP, COMMA, NUM, COUNTER, \
    ADJ, VERB_TA = range(IDS)
NOUNS = (NOUN, SAHEN, NAME)
PARTICLES = (CASE, TOPIC)
SIGNS = (STOP, COMMA)

cost = [[4000] * IDS for _ in range(IDS)]


def rule(before, after, value):
    for b in (before if isinstance(before, tuple) else (before,)):
        for a in (after if isinstance(after, tuple) else (after,)):
            cost[b][a] = value


# The start of the text, and after a sign, is the start of a sentence.
for start in (BOS,) + SIGNS:
    rule(start, NOUNS + (NUM,), 500)
    rule(start, PREFIX, 800)
    rule(start, ADJ, 1000)
    rule(start, (VERB_I, VERB_TA, SURU), 1500)
    rule(start, PARTICLES + (MASU, TA, COUNTER), 8000)
    rule(start, SIGNS, 6000)
rule(SIGNS, BOS, 0)

rule(NOUNS, PARTICLES, 300)
rule(NOUNS, BOS, 800)
rule(NOUNS, NOUNS, 3000)
rule(NOUNS, SIGNS, 500)
rule(NOUNS, (MASU, TA), 6000)
rule(SAHEN, SURU, 200)

rule(PARTICLES, NOUNS, 600)
rule(PARTICLES, (VERB_I, VERB_TA, SURU), 500)
rule(PARTICLES, (ADJ, NUM), 600)
rule(PARTICLES, PREFIX, 700)
rule(PARTICLES, BOS, 3000)
rule(PARTICLES, PARTICLES, 5000)
rule(CASE, TOPIC, 1500)
rule(PARTICLES, SIGNS, 1000)

rule(VERB_I, MASU, 100)
rule(VERB_I, BOS, 3000)
rule(VERB_I, TA, 9000)
rule(VERB_TA, tuple(range(IDS)), 9000)
rule(VERB_TA, TA, 100)
rule(SURU, (BOS,) + SIGNS, 500)
rule(MASU, (BOS,) + SIGNS, 300)
rule(TA, (BOS,) + SIGNS, 300)
rule(TA, NOUNS, 2000)

rule(PREFIX, tuple(range(IDS)), 9000)
rule(PREFIX, NOUNS, 200)

rule(NUM, NUM, 300)
rule(NUM, COUNTER, 100)
rule(NUM, PARTICLES, 500)
rule(NUM, BOS, 1000)
rule(COUNTER, PARTICLES, 300)
rule(COUNTER, BOS, 800)
rule(COUNTER, NOUNS, 2500)

rule(ADJ, NOUNS, 700)
rule(ADJ, (BOS,) + SIGNS, 500)

with open("connection_single_column.txt", "w") as f:
    f.write("%d\n" % IDS)
    for row in cost:
        for value in row:
            f.write("%d\n" % value)
