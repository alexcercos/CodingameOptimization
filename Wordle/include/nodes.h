#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "words.h"


//16 bits in this case
struct ClassifyInfo
{
    int16_t first;
    int16_t last;
    int16_t amount;
    int32_t node_index;
};

struct WordNode
{
    WordStruct guess;
    
    map<int, ClassifyInfo> cls;
    vector<int> unordered_cls_keys; //Only selectable ones (amount>1)

    int32_t next_first;
    int32_t next_amount;

    int32_t parent;
    int p_key;
    int level;
    int first; //Word index

    vector<int16_t> forward_dist;
};

void ResetNode(WordNode &node)
{
    node.cls.clear();
    node.unordered_cls_keys.clear();
    node.forward_dist.clear();
    memset(&node.guess, 0, sizeof(node.guess));
    node.next_first = -1;
    node.next_amount = 0;
    node.parent = -1;
    node.p_key = 0;
    node.level = 0;
    node.first = -1;
}

void PrintNodeInfo(WordNode &node)
{
    cerr<<"guess: "<<hex<<node.guess.letters<<"/"<<node.guess.contained<<dec<<endl;
    cerr<<"cls: "<<node.cls.size()<<" entries (unordered: "<<node.unordered_cls_keys.size()<<")"<<endl;
    cerr<<"first: "<<node.next_first<<" amount: "<<node.next_amount<<endl;
    cerr<<"parent: "<<node.parent<<" parent key: "<<node.p_key<<endl;
    cerr<<"level: "<<node.level<<" first word: "<<node.first<<endl;
    cerr<<"Distribution: ";
    cerr<<"[";
    for (int32_t i=0; i<node.forward_dist.size(); i++)
    {
        cerr<<node.forward_dist[i]<<", ";
    }
    cerr<<"]"<<endl;
}

void CreateNextNodes(int32_t p_index, WordNode (&nodes)[], int32_t &node_i)
{
    assert(p_index>=0);

    assert(nodes[p_index].next_amount==0);
    nodes[p_index].next_first = node_i;

    for (const auto& [key, c] : nodes[p_index].cls)
    {
        if (c.amount<=1) continue;
        nodes[p_index].next_amount++;

        ResetNode(nodes[node_i]);

        nodes[node_i].parent = p_index;
        nodes[node_i].p_key = key;
        nodes[node_i].level = nodes[p_index].level + 1;
        node_i++;
    }

    //Set node index in map
    for (int i=0; i<nodes[p_index].next_amount; i++)
    {
        int next_i = nodes[p_index].next_first + i;
        int key = nodes[next_i].p_key;
        nodes[p_index].cls[key].node_index = next_i;
    }
}
