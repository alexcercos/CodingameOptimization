#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "nodes.h"

void ReadWordFile(WordStruct (&words)[TOTAL_WORDS], string filename="6letters.txt")
{
    ifstream file(filename);

    if (!file.is_open()) 
    {
        cerr << "Error: Could not open file " << filename << endl;
        return;
    }

    string line;
    
    for (int i=0; i<TOTAL_WORDS; i++)
    {
        if (!getline(file, line))
            break;
        
        StringToWord(line, words[i]);
        words[i].next[0] = i+1; //Initialize orderings
    }
    
    words[TOTAL_WORDS-1].next[0] = -1; //Avoid loops

    file.close();
}


void ReadRestrictions(const string filename, WordNode (&nodes)[], int32_t &node_i)
{
    ifstream file(filename);

    if (!file.is_open()) 
    {
        cerr << "Error: Could not open file " << filename << endl;
        return;
    }

    string line;

    //Read first line
    getline(file, line);
    int comma = line.find(",");
    string prev_nodes;
    string word = line.substr(comma+1);

    ResetNode(nodes[0]);
    StringToWord(word, nodes[0].guess);
    nodes[0].first = 0;
    
    while (getline(file, line))
    {
        int comma = line.find(",");
        prev_nodes = line.substr(0, comma);
        word = line.substr(comma+1);

        int c_n = 0;
        int p_key = 0;
        int parent = 0;
        while (prev_nodes.length()>0)
        {
            //Traverse nodes
            int separator = prev_nodes.find(":");
            int next = stoi(prev_nodes.substr(0, separator));

            if (separator==prev_nodes.npos)
                prev_nodes = "";
            else
                prev_nodes = prev_nodes.erase(0, separator + 1);

            if (nodes[c_n].cls.find(next) == nodes[c_n].cls.end())
            {
                if (nodes[c_n].next_first<0) 
                    nodes[c_n].next_first = node_i;

                //Should be true if sorted correctly
                assert(node_i == nodes[c_n].next_amount+nodes[c_n].next_first);
                
                nodes[c_n].next_amount++;
                nodes[c_n].cls[next] = {0,0,0,0};
                nodes[c_n].unordered_cls_keys.push_back(next);
                nodes[c_n].cls[next].node_index = node_i;
                node_i++;
                assert(prev_nodes.length()==0);
            }
            parent = c_n;
            p_key = next;
            c_n = nodes[c_n].cls[next].node_index;
        }
        
        assert(c_n>0);
        ResetNode(nodes[c_n]);
        StringToWord(word, nodes[c_n].guess);
        nodes[c_n].parent = parent;
        nodes[c_n].p_key = p_key;
        nodes[c_n].level = nodes[parent].level + 1;
    }

    file.close();
}

void WriteRestrictionsIterative(ofstream &file, WordNode (&nodes)[])
{
    using Item = pair<int, string>; 
    queue<Item> q;

    q.push({0, ""});

    while (!q.empty()) {
        auto [idx, trail] = q.front();
        q.pop();

        WordNode &node = nodes[idx];

        string word;
        WordToString(node.guess, word);

        file << trail << "," << word << "\n";

        if (!trail.empty())
            trail += ":";

        for (const auto &[key, c] : node.cls)
        {
            int32_t next_n = c.node_index;
            if (next_n<0) continue;
            q.push({next_n, trail + to_string(key)});
        }
    }
}

void SaveRestrictions(const string word, WordNode (&nodes)[], const string id="NEW_")
{
    string filename = "Restrictions/"+id+word+".txt";
    string cachename = "Restrictions/CACHE_"+word+".txt";

    //Rename existing checkpoint (if exists)
    rename(filename.c_str(), cachename.c_str());

    ofstream file(filename, ios::out | ios::trunc);

    if (!file.is_open()) 
    {
        cerr << "Error: Could not open file '" << filename << "'" << endl;
        return;
    }

    WriteRestrictionsIterative(file, nodes);

    file.close();

    //Rename cached checkpoint
    remove(cachename.c_str());
}
