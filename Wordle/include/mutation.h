#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "words.h"

constexpr int PROB_SHUFFLE = 30;
constexpr int PROB_RANDOM =  10;
constexpr int PROB_REPLACE = 60;

void ShuffleWord(WordStruct &word)
{
    for (int i = WORD_SIZE-1; i > 0; i--)
    {
        int newpos = rand() % (i+1);

        if (newpos == i) continue;

        uint32_t letter1 = ((word.letters>>(i * LETTER_BITS))&LETTER_MASK);
        uint32_t letter2 = ((word.letters>>(newpos * LETTER_BITS))&LETTER_MASK);
        
        //Remove
        word.letters &= (~(LETTER_MASK<<(i * LETTER_BITS)));
        word.letters &= (~(LETTER_MASK<<(newpos * LETTER_BITS)));

        //Readd swapped
        word.letters |= (letter1 << (newpos * LETTER_BITS));
        word.letters |= (letter2 << (i * LETTER_BITS));
    }
}

void ReplaceWordLetter(WordStruct &word)
{
    uint32_t letter = 1 + rand() % TOTAL_LETTERS;

    int position = rand() % WORD_SIZE;

    //Modify letter
    word.letters &= (~(LETTER_MASK<<(position * LETTER_BITS)));

    //Add letter
    word.letters |= (letter << (position * LETTER_BITS));

    //Redo contained
    word.contained = 0;
    for (int i = 0; i < WORD_SIZE; i++)
    {
        uint32_t letter = ((word.letters>>(i * LETTER_BITS))&LETTER_MASK) - 1;
        word.contained |= (1 << letter);
    }
}

void RandomWord(WordStruct &word)
{
    memset(&word, 0, sizeof(word));
    for (int i=0; i<WORD_SIZE; i++)
    {
        uint32_t chr = rand() % TOTAL_LETTERS;
        word.contained |= (1<<chr);
        word.letters |= ((chr + 1)<< (i * LETTER_BITS));
    }
}

void MutateWord(WordStruct &word)
{
    if ((rand()%100) < PROB_RANDOM)
        RandomWord(word);
    else if ((rand()%100) < PROB_SHUFFLE)
        ShuffleWord(word);
    
    if ((rand()%100) < PROB_REPLACE)
        ReplaceWordLetter(word);
    
    //Word could stay the same, then ignore
}

WordStruct Crossover(const WordStruct &word1, const WordStruct &word2)
{
    WordStruct w;
    memset(&w, 0, sizeof(w));

    for (int i = 0; i < WORD_SIZE; i++)
    {
        uint32_t letter;
        if ((rand()%100) < 50)
            letter = ((word1.letters>>(i * LETTER_BITS))&LETTER_MASK);
        else
            letter = ((word2.letters>>(i * LETTER_BITS))&LETTER_MASK);
        
        w.letters |= (letter << (i * LETTER_BITS));
    }

    //Redo contained
    w.contained = 0;
    for (int i = 0; i < WORD_SIZE; i++)
    {
        uint32_t letter = ((w.letters>>(i * LETTER_BITS))&LETTER_MASK) - 1;
        w.contained |= (1 << letter);
    }

    return w;
}
