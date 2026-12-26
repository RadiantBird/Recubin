#pragma once

#include <iostream>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <functional>

#include <yaml-cpp/yaml.h>

#ifdef _WIN32
    #undef getClassName // これでInstance::getClassNameがAに化けるのを防ぐ
#endif

class Instance : public std::enable_shared_from_this<Instance> {
    protected:
        using string = std::string;
    public:
        struct InstanceReference {
            std::shared_ptr<Instance> target;
            std::string requiredClass;
            std::string ownerLabel;
            std::function<void(std::shared_ptr<Instance>)> set;
        };
        string Name = "Instance";

        std::weak_ptr<Instance> Parent;
        std::unordered_map<string, std::shared_ptr<Instance>> children = {};

        virtual void onAncestorChanged();
        // 親が付け替わった部分木の全ノードで、setParentから必ず呼ばれる。
        // onAncestorChangedと違い、派生クラスの上書きが基底を呼び忘れても漏れない
        // ので、祖先構造に依存するキャッシュの更新はここで行う。
        virtual void refreshHierarchyCache() {}
        virtual void onChildrenChanged();
        virtual void setParent(std::shared_ptr<Instance> newParent);
        // Parent が nil になった直後に呼ばれる。Luau 参照中の未親付け Instance を
        // エンジン側で保持するために使う。未設定なら何もしない。
        using UnparentedHook = void (*)(const std::shared_ptr<Instance>&);
        static void setUnparentedHook(UnparentedHook hook);

        // Name を変更する唯一の正しい経路。親の children マップとの整合を保つ。
        // 兄弟と名前が衝突する場合は上書きせず、一意な名前へずらして警告する。
        void renameTo(const std::string& newName);
        void lockRuntimeName() { m_runtimeNameLocked = true; }
        bool isRuntimeNameLocked() const { return m_runtimeNameLocked; }
        bool renameToAuthoritative(const std::string& newName);
        void setAssetRepairRequired(bool required) { m_assetRepairRequired = required; }
        bool isAssetRepairRequired() const {
            return m_assetRepairRequired || !m_assetRepairWarnings.empty();
        }
        void setAssetRepairWarnings(const std::vector<std::string>& warnings);
        void addAssetRepairWarning(const std::string& warning);
        void clearAssetRepairWarnings() {
            m_assetRepairRequired = false;
            m_assetRepairWarnings.clear();
        }
        const std::vector<std::string>& assetRepairWarnings() const {
            return m_assetRepairWarnings;
        }
        void setHasMissingAssetReference(bool missing) { m_hasMissingAssetReference = missing; }
        bool hasMissingAssetReference() const {
            return m_hasMissingAssetReference || !m_missingAssetReferences.empty();
        }
        void setMissingAssetReferences(const std::vector<std::string>& references);
        void addMissingAssetReference(const std::string& reference);
        const std::vector<std::string>& missingAssetReferences() const {
            return m_missingAssetReferences;
        }
        bool needsAssetRepair() const {
            return isAssetRepairRequired() || hasMissingAssetReference();
        }

        Instance* findFirstAncestorWorkspace();
        Instance* findFirstAncestorSystem();

        // stopAt(除外) までの "\\" 区切り相対パス。getChildByPath と対になる形式
        std::string getPathUpTo(Instance* stopAt);
        // Workspace 配下なら Workspace 相対、外なら最上位祖先相対
        std::string getWorkspaceRelativePath();

        Instance(string name);

        // Poolから再貸出しする前に、派生クラスが実行時状態を初期化する。
        virtual void init() {
            m_assetRepairRequired = false;
            m_hasMissingAssetReference = false;
            m_assetRepairWarnings.clear();
            m_missingAssetReferences.clear();
        }

        virtual string getClassName();
        virtual bool IsA(std::string className);

        // YAMLなどからプロパティを設定するためのインターフェース
        virtual void setProperty(const std::string& name, const YAML::Node& value);

        Instance* getChild(string child_name);
        Instance* getChildByPath(const std::string& path);
        const std::unordered_map<string, std::shared_ptr<Instance>>& getChildren();
        std::uint64_t getChildrenRevision() const { return m_childrenRevision; }

        virtual void addChild(std::shared_ptr<Instance> child);
        bool removeChild(string name);

        string getFullPath() const;

        virtual std::shared_ptr<Instance> clone() const;

        // 制約（Weld/Rope/Rod/Motor）等がクローン先の参照へ張り替えるための仕組み。
        // orig Instance* -> clone shared_ptr<Instance> の対応表（型は問わず全ノードを含む）。
        using CloneRemap = std::unordered_map<Instance*, std::shared_ptr<Instance>>;
        // 既定 no-op。参照を持つ派生クラスが自分のメンバを map で引いて差し替える。
        virtual void remapClonedInstances(const CloneRemap&) {}
        // Enumerate persistent typed references for editor operations such as
        // replacing an instance.  Implementations must provide a setter so
        // commands can snapshot and restore the exact pointer.
        virtual void collectInstanceReferences(std::vector<InstanceReference>&) {}

        // orig と clone を子名でペアリングして並行走査し、clone 内の制約参照を
        // clone 側のキューブへ張り替える（アセンブリ剛体がクローンで壊れないように）。
        static void rebindClonedConstraints(const Instance& orig, Instance& clone);

        // clone() した上で制約参照をクローン側へ張り替えた完全なサブツリーを返す。
        std::shared_ptr<Instance> cloneTree() const;

        // 複数ルートを一つの複製単位としてクローンする。選択された Cube と Weld のように、別ルート間の参照も複製先へ張り替える。
        static std::vector<std::shared_ptr<Instance>> cloneForest(
            const std::vector<std::shared_ptr<Instance>>& roots);

        virtual ~Instance();

    private:
        // 名前の衝突を解決する(base, base1, base2, ...)。無名のまま大量に追加すると毎回
        // 先頭から探して二乗になるため、baseごとに次の候補を覚える。子が減る(解除・改名)と
        // 空きができるので、そのときは破棄する。
        static std::string uniqueChildName(const Instance& parent, const std::string& base);
        mutable std::unordered_map<std::string, int> m_nameSuffixHints;
        bool m_runtimeNameLocked = false;
        bool m_assetRepairRequired = false;
        bool m_hasMissingAssetReference = false;
        std::vector<std::string> m_assetRepairWarnings;
        std::vector<std::string> m_missingAssetReferences;
        std::uint64_t m_childrenRevision = 0;
};
