# PoolService

`Instance.pick(className)` は、Pool whitelist に登録されたクラスを再利用する。
利用可能なオブジェクトが無ければ、既存の `Instance.new(className)` と同じ factory
で新規生成する。whitelist 外のクラスは warning を出して Pool を使わず、通常の
`Instance.new` へフォールバックする。

`Instance.throw(instance)` は Pool から借りたオブジェクトだけを返却対象とする。
子が残っている、whitelist 外、Pool 未借用などの拒否条件は、親を外す前にすべて
確認する。拒否した throw はシーン上の Parent を変えない。受理した場合だけ
`setParent(nullptr)` で Workspace の描画・物理登録を解除してから保管する。
返却成功後は Pool だけが Instance を所有し、Luau 側の `s_ownedInstances` からは外す。
Pool 外の Instance や未対応クラスの返却は warning を出して拒否する。

Instance は既存の親子ツリーが `shared_ptr` を所有するため、Pool の内部 storage も
`shared_ptr` を使う。vector が再配置されても `Instance` 本体は移動せず、借用中の
Instance は active map で追跡する。再貸出し時と返却時は `Instance::init()` を実行し、
Size、subclass 固有値、Touched などの Signal listener をクラス既定へ戻す。
