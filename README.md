[![Docs](https://img.shields.io/badge/docs-available-blue?style=flat&logo=readthedocs)](./docs)
[![License: MIT](https://img.shields.io/badge/license-MIT-green?style=flat)](./LICENSE.md)
[![Platform](https://img.shields.io/badge/platform-Linux-blue?style=flat&logo=linux)](#)
[![Python](https://img.shields.io/badge/python-3.10%2B-blue?style=flat&logo=python)](#)
[![GitHub stars](https://img.shields.io/github/stars/SpaceNetLab/starpike-ntn?style=flat&logo=github)](https://github.com/SpaceNetLab/starpike-ntn/stargazers)
[![GitHub forks](https://img.shields.io/github/forks/SpaceNetLab/starpike-ntn?style=flat&logo=github)](https://github.com/SpaceNetLab/starpike-ntn/network/members)
[![GitHub issues](https://img.shields.io/github/issues/SpaceNetLab/starpike-ntn?style=flat&logo=github)](https://github.com/SpaceNetLab/starpike-ntn/issues)
---

<table>
    <tr>
      <td width="300" valign="top">
        <img width="300" src="./docs/assets/starpike.png" alt="Starpike DTC Emulation" />
      </td>
      <td valign="top">
        <p><strong>Large-scale Emulation Platform for Emerging Direct-to-cell Satellite Networks</strong></p>
        <p>
            <b>STARPIKE</b> provides a software-defined experimental platform for large-scale <a href="https://starlink.com/st/business/mobile">direct-to-cell satellite network</a> emulation, enabling systematic studies of <a href="https://www.3gpp.org/technologies/deep-dive/ntn-overview">Non-Terrestrial Networks (3GPP NTN)</a> at scale.
            <b>STARPIKE</b> advances SOTAs through a tightly integrated engineering stack
            that combines trace-based OpenAirInterface and UERANSIM subsystems.
        </p>
      </td>
    </tr>
</table>

## Quick start

Use Linux, Python 3.10+, Docker, and Docker Compose.

```bash
git clone https://github.com/SpaceNetLab/starpike-ntn.git
cd starpike-ntn

python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python starpike/deployment/docker/generate-configs.py \
  --scenario starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml \
  --output-dir /tmp/starpike-compose
```

This generates a one-pair OAI configuration. Follow the
[OAI deployment guide](starpike/deployment/docker/README.md) to build images
and start the core and UE/gNB pair. For the lightweight backend, use the
[UERANSIM-NTN guide](ueransim-ntn/ntn-litesys/README.md).

## Docs

How to Start:

- [Environment setup](docs/env_setting.md)
- [OAI-NTN configuration](docs/oai_extension.md)
- [NTN dataflow](docs/oai_ntn_dataflow.md)

Code Structure:

| Directory | Contents |
| --- | --- |
| [starpike/](starpike/README.md) | OpenAirInterface with NTN extension, Open5GS|
| [ueransim-ntn/](ueransim-ntn/README.md) | UERANSIM with NTN extension |
| [docs/](docs/env_setting.md) | Setup, configuration, and NTN dataflow |

## Questions and feedback

If Starpike helps your research or project, please cite our paper:

```bibtex
@inproceedings{infocom27hu,
  title={Starpike: Scaling Non-Terrestrial Network Emulation via Adaptive Workload Sparsification},
  author={Hu, Boxuan and Lai, Zeqi and Liu, Guanzuo and Wu, Qian and Li, Hewu and Li, Yuanjie and Liu, Jun and Shan, Danfeng},
  booktitle={IEEE International Conference on Computer Communications (INFOCOM)}, year={2027}
} 
```

**(1) Contributing:**

We welcome contributions from the community! Starpike is actively developed at **[SpaceNet Lab - Tsinghua](https://github.com/SpaceNetLab)**.

1. **Fork** the repository
2. **Create** a feature branch
3. **Commit** your changes
4. **Open** a Pull Request

**(2) Contact & Support:**

* For technical questions and feature requests, please use GitHub Issues or PRs.
* For collaborations and partnerships, please contact us at:
    * `zeqilai AT tsinghua.edu.cn`
    * `hbx26 AT mails.tsinghua.edu.cn`

## License

[MIT license](LICENSE.md)
