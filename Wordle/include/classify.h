#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "words.h"
#include "nodes.h"

//Level 0 is default

void ClassifyWords(WordNode &node, WordStruct (&words)[TOTAL_WORDS], bool reset = true)
{
    int index = node.first;

    node.unordered_cls_keys.clear();

    if (reset)
    {
        node.cls.clear();
        node.next_amount = 0;
    }
    else //Avoid deleting node indexes
    {
        for (const auto& [key, c] : node.cls)
            node.cls[key].amount = 0;
        
    }

    assert(node.level>=0);
    assert(index>=0);

    while (index>=0)
    {
        int res = Evaluate(node.guess, words[index]);

        if (node.cls.find(res)==node.cls.end()) //Not contained
        {
            node.cls[res] = {0,0,0,0};
            node.cls[res].node_index = -1;
        }

        if (node.cls[res].amount==0)
        {
            node.cls[res].first = index;
            node.cls[res].last = index;
        }
        else
        {
            int last_i = node.cls[res].last;
            assert(index>0);
            words[last_i].next[node.level+1] = index;
            node.cls[res].last = index;
        }
        node.cls[res].amount++;
        assert((node.cls[res].first==node.cls[res].last) != (node.cls[res].amount>1));

        words[index].next[node.level+1] = -1;

        index = words[index].next[node.level];
        if (index==0)
        {
            cerr<<"Is reset: "<<reset<<endl;
            assert(index!=0); //Prev level should be classified
        }
    }
    
    //Set unordered keys with valid keys
    for (const auto& [key, c] : node.cls)
    {
        if (c.amount<=1) continue;
        node.unordered_cls_keys.push_back(key);
    }
}

void ClassifyNodesRecursive(WordNode &node, WordNode (&nodes)[], WordStruct (&words)[TOTAL_WORDS])
{
    assert(node.guess.letters>0);

    ClassifyWords(node, words, false); //Used for restrictions

    for (const auto& [key, c] : node.cls)
    {
        int32_t next_n = c.node_index;
        if (next_n<0) continue;

        nodes[next_n].first = c.first; //Set first word
        ClassifyNodesRecursive(nodes[next_n], nodes, words);
    }
}

float Entropy(const WordNode &node)
{
    float sum = 0.0;
    float total = 0.0;
    for (const auto& [key, c] : node.cls)
        total += c.amount;
    for (const auto& [key, c] : node.cls)
    {
        assert(c.amount > 0);
        
        float p = c.amount / total;
        sum += p * log2(p);
    }

    return sum;
}

vector<pair<float, WordStruct>> BestEntropyNodesRecursive(int n_i, WordNode (&nodes)[], WordStruct (&words)[TOTAL_WORDS], int32_t &node_i, int keepBest=1)
{
    assert(n_i>=0);

    assert(keepBest>0);
    vector<pair<float, WordStruct>> topWords;
    
    int curr_index = nodes[n_i].first;
    while (curr_index>=0)
    {
        nodes[n_i].guess = words[curr_index];

        ClassifyWords(nodes[n_i], words);

        float entropy = Entropy(nodes[n_i]);
        curr_index = words[curr_index].next[nodes[n_i].level];

        //Keep best words
        if (topWords.size() == keepBest && entropy >= topWords.back().first)
            continue;
        
        // Find where to insert
        auto pos = lower_bound(
            topWords.begin(), topWords.end(), entropy,
            [](const auto &entry, float value) {
                return entry.first < value;
            });

        // Insert new entry
        topWords.insert(pos, {entropy, nodes[n_i].guess});

        if (topWords.size() > keepBest)
            topWords.pop_back();
    }

    nodes[n_i].guess = topWords[0].second;
    ClassifyWords(nodes[n_i], words);

    //Create next nodes
    CreateNextNodes(n_i, nodes, node_i);

    for (const auto& [key, c] : nodes[n_i].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;

        nodes[next_n].first = c.first;
        BestEntropyNodesRecursive(next_n, nodes, words, node_i);
    }

    return topWords;
}

void ProbabilisticEntropy(int n_i, WordNode (&nodes)[], WordStruct (&words)[TOTAL_WORDS], int32_t &node_i, mt19937 &rng)
{
    assert(n_i>=0);

    vector<pair<float, WordStruct>> weighted_words;
    
    float total_softmax = 0.0f;

    int curr_index = nodes[n_i].first;
    while (curr_index>=0)
    {
        nodes[n_i].guess = words[curr_index];
        ClassifyWords(nodes[n_i], words);

        float entropy = Entropy(nodes[n_i]);
        curr_index = words[curr_index].next[nodes[n_i].level];

        float softmax = exp(-entropy); //Entropy is negative
        total_softmax += softmax;
        
        weighted_words.push_back({softmax, nodes[n_i].guess});
    }

    //Compute cummulative probability
    float cumulative = 0.0f;
    for (int i=0; i<weighted_words.size(); i++)
    {
        weighted_words[i].first /= total_softmax;
        cumulative += weighted_words[i].first;
        weighted_words[i].first = cumulative;
    }

    //Pick random word (weighted)

    uniform_real_distribution<float> dist(0.0f, cumulative);
    float r = dist(rng);

    auto pos = lower_bound(
        weighted_words.begin(), weighted_words.end(), r,
        [](const auto &entry, float value) {
            return entry.first < value;
        });
    assert(pos != weighted_words.end());

    nodes[n_i].guess = pos->second;
    ClassifyWords(nodes[n_i], words);

    //Create next nodes
    CreateNextNodes(n_i, nodes, node_i);

    for (const auto& [key, c] : nodes[n_i].cls)
    {
        int next_n = c.node_index;
        if (next_n<0) continue;

        nodes[next_n].first = c.first;
        //Best for next levels
        BestEntropyNodesRecursive(next_n, nodes, words, node_i);
    }
}