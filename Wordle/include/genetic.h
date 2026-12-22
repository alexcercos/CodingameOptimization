#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "words.h"
#include "classify.h"
#include "mutation.h"

constexpr uint32_t POPULATION_SIZE = 100;
constexpr uint32_t MUTATION_PROB = 20;
constexpr uint32_t SELECT_SIZE = 30;
constexpr uint32_t NONSELECT_SIZE = 10;
constexpr uint32_t RANDOM_SIZE = 10;
constexpr uint32_t LIMIT_DICT_SIZE = 1000;

constexpr uint32_t EXCLUDE_LIMIT = 25;

constexpr uint32_t GA_CROSS = SELECT_SIZE+NONSELECT_SIZE;

static_assert(SELECT_SIZE+NONSELECT_SIZE+RANDOM_SIZE<POPULATION_SIZE);
static_assert(POPULATION_SIZE>0);
static_assert(EXCLUDE_LIMIT<SELECT_SIZE);

void InitializePopulation(vector<WordStruct> &population)
{
    population.resize(POPULATION_SIZE);
    for (size_t i = 0; i < POPULATION_SIZE; ++i)
        RandomWord(population[i]);
}

void NextGeneration(
    vector<WordStruct> &population, 
    unordered_map<uint32_t, float> &score_dict, 
    unordered_set<uint32_t> &excluded_words,
    WordStruct (&words)[TOTAL_WORDS],
    int depth_level, int initial_index)
{
    if (score_dict.size()>LIMIT_DICT_SIZE)
        score_dict.clear();

    //Review excluded words
    for (int i=0; i<POPULATION_SIZE; i++)
    {
        if (excluded_words.find(population[i].letters)==excluded_words.end())
            continue;
        
        if (rand()%2==0)
            MutateWord(population[i]);
        else
            RandomWord(population[i]);
    }

    //Evaluate population
    for (auto &w : population)
    {
        if (score_dict.find(w.letters)!=score_dict.end())
            continue;
        
        //Calculate entropy
        WordNode tempNode;
        tempNode.guess = w;
        tempNode.first = initial_index;
        tempNode.level = depth_level;
        ClassifyWords(tempNode, words);
        score_dict[w.letters] = Entropy(tempNode);
    }

    //Sort

    sort(population.begin(), population.end(),
    [&](const WordStruct &a, const WordStruct &b) {
        if (score_dict[a.letters] == score_dict[b.letters])
            return a.letters < b.letters;
        return score_dict[a.letters] < score_dict[b.letters];
    });

    //Test best for exclusion
    if (EXCLUDE_LIMIT>0)
    {
        if (population[0].letters==population[EXCLUDE_LIMIT-1].letters)
            excluded_words.insert(population[0].letters);
    }

    random_device rd; mt19937 g(rd());
    shuffle(population.begin() + SELECT_SIZE, population.end(), g);

    for (int i=0; i<RANDOM_SIZE; i++)
        RandomWord(population[i+SELECT_SIZE+NONSELECT_SIZE]);

    //Reproduce
    for (int i=SELECT_SIZE+NONSELECT_SIZE+RANDOM_SIZE; i<POPULATION_SIZE; i++)
        population[i] = Crossover(population[rand()%GA_CROSS],population[rand()%GA_CROSS]);
}

void KeepBest(
    vector<pair<float, WordStruct>> &topN_words, 
    const vector<WordStruct> &population, 
    unordered_map<uint32_t, float> &score_dict,
    int keepBest=1)
{
    for (int p=0; p<SELECT_SIZE; p++)
    {
        const WordStruct &w = population[p];
        float score = score_dict[w.letters];

        if (topN_words.size() == keepBest && score >= topN_words.back().first)
            break;

        //Test if contained
        auto dupl = find_if(topN_words.begin(), topN_words.end(),
            [&](const auto &entry) { return entry.second.letters == w.letters; });
        if (dupl != topN_words.end())
            continue;
        
        // Find where to insert
        auto pos = lower_bound(
            topN_words.begin(), topN_words.end(), score,
            [](const auto &entry, float value) {
                return entry.first < value;
            });

        // Insert new entry
        topN_words.insert(pos, {score, w});

        if (topN_words.size() > keepBest)
            topN_words.pop_back();
    }
}
