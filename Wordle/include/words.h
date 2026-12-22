#pragma once
#include <bits/stdc++.h>

using namespace std;


constexpr int WORD_SIZE = 6;
constexpr int TOTAL_WORDS = 9935;
constexpr int TOTAL_LETTERS = 26;
constexpr int LETTER_BITS = 5;
constexpr uint32_t LETTER_MASK = 0x1f;
constexpr int GUESS_POSSIBILITIES = 729;
constexpr int MAX_LEVELS = 20;

constexpr int CORRECT_POS = GUESS_POSSIBILITIES - 1;

constexpr int bitshifts[WORD_SIZE] = {1,3,9,27,81,243};

struct WordStruct
{
    uint32_t letters;
    uint32_t contained;

    int16_t next[MAX_LEVELS];
};

void ResetWordsNext(WordStruct (&words)[TOTAL_WORDS])
{
    for (int i=0; i<TOTAL_WORDS; i++)
    {
        for (int lev=1; lev<MAX_LEVELS; lev++)
            words[i].next[lev] = 0; 
    }
}

//All string caps letter
void StringToWord(const string &str, WordStruct &word)
{
    memset(&word, 0, sizeof(word));
    for (int i=0; i<WORD_SIZE; i++)
    {
        word.contained |= (1<<(str[i]-'A'));
        word.letters |= ((str[i]-'A' + 1)<< (i * LETTER_BITS));
    }
}

void WordToString(const WordStruct &word, string &str)
{
    str = "";
    
    for (int i=0; i<WORD_SIZE; i++)
    {
        str += char(((word.letters>>(i * LETTER_BITS))&LETTER_MASK)+'A'-1);
    }
}

int Evaluate(const WordStruct &guess, const WordStruct &correct)
{
    uint32_t letters = guess.letters ^ correct.letters;
    uint32_t coincident = letters | (letters>>2);
    coincident |= (coincident>>1);
    coincident |= (coincident>>1);
    
    int result = 0;

    for (int i=0; i<WORD_SIZE; i++)
    {
        int curr = 1-(coincident>>(i * LETTER_BITS))&1;
        int letter_i = (-1+(guess.letters>>(i * LETTER_BITS))&LETTER_MASK);
        curr += (correct.contained & (1 << letter_i))>0 ? 1 : 0;
        result += bitshifts[i] * curr;
    }

    return result;
}
